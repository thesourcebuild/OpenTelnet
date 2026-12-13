"""
OpenTelnet's MicroPython port: a connection's I/O over a socket, listening, accepting,
connecting, and waiting for input on one connection or many, on network boards (Pico W,
ESP32, ...) and the unix port. The twin of ports/socket/otelnet_socket.c, with the same rules:

- every socket is non-blocking, so receiving never waits: the session loop waits with
  ``Connection.wait()`` or ``wait_any()``, which return at once while the connection still
  has input to decode (``t.pending()``);
- a send waits for room, but gives up once the whole call has taken SEND_DEADLINE_MS, progress
  or not, so a client that stops reading ends its session;
- no Nagle delay (TCP_NODELAY) where the port has it.

**Dead peers.** MicroPython can't set up TCP keepalive (its lwIP ports ignore SO_KEEPALIVE,
and no port sets the probe timing), so the probe is a Telnet NOP: a connection that has
received nothing for KEEPALIVE_IDLE_MS is sent one, and again every KEEPALIVE_INTERVAL_MS
while it stays silent (sent from wait() and wait_any()). A peer that is there acknowledges it
and ignores it (RFC 854); one that is gone never does, TCP gives up retransmitting it, and the
connection fails, which ends the session. The probe never waits: it goes out whole when the
socket has room for it now; with no room, TCP is still delivering what it holds (and gives up
on a peer that is gone by itself), and the probe waits for the next interval. A probe that
fails, or goes out only in part, ends the connection (``t.end()``): the wait reports it
ready, and the next decoding call returns ERR.

**Urgent data.** A Telnet Synch sends its DM as TCP urgent data. lwIP (the boards) has no
out-of-band data: the DM stays in the stream, where it decodes as the no-op it is. Where a
port's socket module names SO_OOBINLINE, it is set, to the same effect. The unix port names
neither SO_OOBINLINE nor MSG_OOB: there the system takes the DM out of the stream, and the
IAC before it swallows the byte after it (a warning, and that byte lost).

Copy the ``otelnet`` package (``python/otelnet/*.py`` or their ``.mpy`` files, without
``port_cpython.py``) and this file to the board. One connection at a time::

    # The longest one wait: the loop gets back to its other work (WiFi, timers, idle
    # timeouts) at least this often. The application's choice.
    LOOP_WAIT_MS = 1000

    listener = otelnet_port_mp.listen(2323)
    while True:
        conn = listener.accept(LOOP_WAIT_MS)  # None: nobody came (wait again)
        if conn is not None:
            srv = server.Server(conn.recv, conn.send)
            conn.attach(srv.t)
            srv.negotiate()
            while conn.wait(LOOP_WAIT_MS) >= 0 and srv.t.available() >= 0:
                listener.refuse_waiting()    # one session at a time
                ...                          # srv.t.read() while available() is 1
            conn.close()

Timeouts are in milliseconds. No recursion.
"""

import errno
import select
import socket
import time

from otelnet import core
from otelnet import opcodes as op

SEND_DEADLINE_MS = 5000  # the longest one send call may take

# Dead-peer detection (see the module docstring)
KEEPALIVE_IDLE_MS = 60000
KEEPALIVE_INTERVAL_MS = 10000

ACCEPT_BACKOFF_MS = 100  # the pause after a failed accept
REFUSE_MAX = 8           # the most clients one refuse_waiting() turns away

_BAD = select.POLLERR | select.POLLHUP
_NOP = bytes((op.CMD_IAC, op.CMD_NOP))  # the keepalive probe


def _ready(poller, sock, events, timeout_ms):
    """The events sock (registered with poller) has within timeout_ms, an error or the peer's
    close included; 0 on timeout. Each object keeps its poller, so waiting allocates nothing
    after its first wait (ipoll() allocates its result tuple once per poller)."""
    found = 0
    poller.modify(sock, events)
    for entry in poller.ipoll(max(timeout_ms, 0)):
        found = entry[1]
    return found


def _setup(sock):
    """A connected socket: non-blocking; no Nagle delay, and urgent data in the stream, where
    the port has them."""
    sock.setblocking(False)
    if hasattr(socket, "TCP_NODELAY"):  # the unix port has no such constant
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    if hasattr(socket, "SO_OOBINLINE"):  # see the module docstring
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_OOBINLINE, 1)


class Connection:
    """A connected socket: its I/O for the connection (recv, send), waiting, and closing."""

    def __init__(self, sock):
        _setup(sock)
        self.sock = sock
        self.t = None
        self.ready = False  # set by wait_any()
        self._poll = select.poll()
        self._poll.register(sock, select.POLLIN)
        self._quiet_since = time.ticks_ms()
        self._probe_after = KEEPALIVE_IDLE_MS

    def attach(self, t):
        """Keep t, the connection on this socket, for wait(), wait_any() and close()."""
        self.t = t

    def recv(self, max_len):
        """What the peer has sent so far, without waiting: b"" when none is waiting, None when
        the peer closed the connection or it failed."""
        out = None
        if self.sock is not None:
            try:
                raw = self.sock.recv(max_len)
                out = raw if raw else None  # b"": the peer closed the connection
            except OSError as e:
                out = b"" if e.errno == errno.EAGAIN else None
            if out:
                self._quiet_since = time.ticks_ms()
                self._probe_after = KEEPALIVE_IDLE_MS
        return out

    def send(self, data):
        """Send all of data, waiting for room, until SEND_DEADLINE_MS has passed since the
        call began. True, or False on failure."""
        deadline = time.ticks_add(time.ticks_ms(), SEND_DEADLINE_MS)
        view = memoryview(data)
        ok = self.sock is not None
        while ok and len(view) > 0:
            try:
                n = self.sock.send(view)
            except OSError as e:
                n = 0
                ok = e.errno == errno.EAGAIN  # anything else: the peer is gone
            if n:
                view = view[n:]
            elif ok:
                # No room (EAGAIN, or nothing taken): wait for the peer to take some, within
                # the call's deadline
                left = time.ticks_diff(deadline, time.ticks_ms())
                ok = left > 0 and (_ready(self._poll, self.sock, select.POLLOUT, left) & _BAD) == 0
        return ok

    def wait(self, timeout_ms):
        """Wait until there is input, or timeout_ms has passed; probe a silent peer first.
        Return 1 at once while the connection has input left to decode, or when a probe
        failed (the next decoding call reports it). Return 1 when input is waiting (or the
        peer closed or the socket failed: the next decoding call reports it), 0 on timeout,
        ERR when there is no socket."""
        rc = core.ERR
        if self.sock is not None:
            if not self._keepalive() or (self.t is not None and self.t.pending()):
                rc = 1
            else:
                rc = 1 if _ready(self._poll, self.sock, select.POLLIN, timeout_ms) else 0
        return rc

    def close(self):
        """End the attached connection (t.end()), close the socket. Safe to call twice."""
        if self.t is not None:
            self.t.end()
            self.t = None
        if self.sock is not None:
            self._poll.unregister(self.sock)
            self.sock.close()
            self.sock = None

    def _keepalive(self):
        """Probe a peer that has been silent, without waiting (see the module docstring).
        Every message the connection sends goes out whole before its call returns, so the
        probe never lands inside one. Return False when the probe failed, which ends the
        connection (t.end())."""
        ok = True
        if self.t is not None and \
                time.ticks_diff(time.ticks_ms(), self._quiet_since) >= self._probe_after:
            # No room now: the next interval. A socket that failed: the wait reports it.
            found = _ready(self._poll, self.sock, select.POLLOUT, 0)
            if (found & select.POLLOUT) != 0 and (found & _BAD) == 0:
                try:
                    sent = self.sock.send(_NOP)
                except OSError as e:
                    sent = 0 if e.errno == errno.EAGAIN else -1  # -1: the peer is gone
                # Part of it would leave a lone IAC in the stream
                ok = sent == 0 or sent == len(_NOP)
            self._quiet_since = time.ticks_ms()
            self._probe_after = KEEPALIVE_INTERVAL_MS
            if not ok:
                self.t.end()
        return ok


class Listener:
    """A listening socket: accept(), refuse_waiting(), and a place in wait_any()."""

    def __init__(self, sock):
        self.sock = sock
        self.t = None       # never a connection: wait_any() only asks its socket
        self.ready = False  # set by wait_any(): a client waits to be accepted
        self._poll = select.poll()
        self._poll.register(sock, select.POLLIN)

    def accept(self, timeout_ms):
        """Accept a client, waiting up to timeout_ms for one. Return a Connection, or None
        when none came or the accept failed (after ACCEPT_BACKOFF_MS, so a loop around it
        can't spin on an error that persists)."""
        conn = None
        failed = self.sock is None
        if not failed and _ready(self._poll, self.sock, select.POLLIN, timeout_ms):
            try:
                sock, _ = self.sock.accept()
                try:
                    conn = Connection(sock)
                except OSError:
                    sock.close()
                    failed = True
            except OSError as e:
                # The client left before it was accepted: none came
                failed = e.errno not in (errno.EAGAIN, errno.ECONNABORTED)
        if failed:
            time.sleep_ms(ACCEPT_BACKOFF_MS)
        return conn

    def refuse_waiting(self):
        """Close every client waiting to be accepted (up to REFUSE_MAX), without waiting.
        Return how many were turned away."""
        refused = 0
        more = self.sock is not None
        while more and refused < REFUSE_MAX:
            more = _ready(self._poll, self.sock, select.POLLIN, 0) != 0
            if more:
                try:
                    sock, _ = self.sock.accept()
                    sock.close()
                    refused += 1
                except OSError:
                    more = False
        return refused

    def close(self):
        """Close the listening socket. Safe to call twice."""
        if self.sock is not None:
            self._poll.unregister(self.sock)
            self.sock.close()
            self.sock = None


def listen(port, backlog=1):
    """Listen on port, on every IPv4 address; a restarted server can listen again at once
    (SO_REUSEADDR). Return a Listener, or None on failure."""
    listener = None
    sock = None
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(socket.getaddrinfo("0.0.0.0", port)[0][-1])
        sock.listen(backlog)
        sock.setblocking(False)
        listener = Listener(sock)
    except OSError:
        if sock is not None:
            sock.close()
    return listener


def _try_connect(info, deadline):
    """Connect to one address (a getaddrinfo() entry) before deadline (ticks_ms): a
    Connection, or None (an address no socket can be made for, such as IPv6 where the port
    has none, included)."""
    conn = None
    sock = None
    try:
        sock = socket.socket(info[0], socket.SOCK_STREAM)
        poller = select.poll()
        poller.register(sock, select.POLLOUT)
        _setup(sock)
        ok = True
        try:
            sock.connect(info[-1])
        except OSError as e:
            # Non-blocking: the connection completes in the background. It is checked at
            # least once (a deadline already passed: without waiting)
            ok = e.errno in (errno.EINPROGRESS, errno.EAGAIN)
            if ok:
                left = max(time.ticks_diff(deadline, time.ticks_ms()), 0)
                found = _ready(poller, sock, select.POLLOUT, left)
                ok = (found & select.POLLOUT) != 0 and (found & _BAD) == 0
        poller.unregister(sock)
        if ok:
            conn = Connection(sock)
    except OSError:
        conn = None
    if conn is None and sock is not None:
        sock.close()
    return conn


def connect(host, port, timeout_ms):
    """Connect to host (a name or an address) on port, trying each of its addresses until one
    connects or timeout_ms has passed. Name resolution is the port's and is not bounded by
    timeout_ms: the time counts once the name is resolved, and the first address is always
    tried. A timeout_ms of 0 only checks: each address is tried once, without waiting, so
    only a connection made at once succeeds. Return a Connection, or None."""
    conn = None
    try:
        infos = socket.getaddrinfo(host, port, 0, socket.SOCK_STREAM)
    except (OSError, ValueError):
        infos = []  # no such name, or none can be
    deadline = time.ticks_add(time.ticks_ms(), max(timeout_ms, 0))
    first = True
    for info in infos:
        if conn is None and (first or timeout_ms <= 0 or
                             time.ticks_diff(deadline, time.ticks_ms()) > 0):
            conn = _try_connect(info, deadline)
        first = False
    return conn


def wait_any(conns, timeout_ms):
    """Wait until one of conns (Connections, Listeners, or None for an unused slot) has
    input, or timeout_ms has passed, and set each one's ready; probe silent peers first.
    Return at once for those whose connection has input left to decode, or whose probe
    failed. A Listener is ready when a client waits to be accepted. Return how many are
    ready (0 on timeout). Each call builds one poll object over the sockets it is given
    (Connection.wait() allocates nothing)."""
    ready = 0
    poller = select.poll()
    waiting = 0
    for c in conns:
        if c is not None:
            attached = c.sock is not None and c.t is not None
            failed = attached and not c._keepalive()
            c.ready = failed or (attached and c.t.pending())
            ready += 1 if c.ready else 0
            if c.sock is not None:
                poller.register(c.sock, select.POLLIN)
                waiting += 1
    timeout = 0 if ready > 0 else max(timeout_ms, 0)
    if waiting == 0:
        time.sleep_ms(timeout)  # nothing to wait on: an empty wait is a sleep
    else:
        for entry in poller.ipoll(timeout):
            for c in conns:
                if c is not None and c.sock is entry[0] and not c.ready:
                    c.ready = True
                    ready += 1
        for c in conns:
            if c is not None and c.sock is not None:
                poller.unregister(c.sock)
    return ready
