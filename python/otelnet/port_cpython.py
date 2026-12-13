"""
OpenTelnet's CPython port: a connection's I/O over a socket, listening, accepting,
connecting, and waiting for input on one connection or many. The twin of
ports/socket/otelnet_socket.c, with the same rules:

- every socket is non-blocking, so receiving never waits: the session loop waits with
  ``Connection.wait()`` or ``wait_any()``, which return at once while the connection still
  has input to decode (``t.pending()``);
- a send waits for room, but gives up once the whole call has taken SEND_DEADLINE seconds,
  progress or not, so a client that stops reading ends its session;
- a connected socket has no Nagle delay (TCP_NODELAY), has TCP keepalive (a peer that
  vanished is dropped), and keeps urgent data in the stream (SO_OOBINLINE: the DM of a
  Telnet Synch, sent as TCP urgent data, is decoded in its place). A failed send is an
  error, never SIGPIPE: MSG_NOSIGNAL where the system has it, SO_NOSIGPIPE on macOS, and
  Windows has no SIGPIPE;
- no socket is inherited by a program the process starts (Python's default, PEP 446);
- waiting takes no descriptor: each Connection and Listener keeps one select.poll() (Linux,
  macOS, the BSDs), and Windows waits with select.select().

One connection at a time::

    # The longest one wait, in seconds: the loop gets back to its other work (timers, idle
    # timeouts, Ctrl+C on Windows) at least this often. The application's choice.
    LOOP_WAIT = 1.0

    listener = port_cpython.listen(2323)
    while True:
        conn = listener.accept(LOOP_WAIT)    # None: nobody came (wait again)
        if conn is not None:
            srv = server.Server(conn.recv, conn.send)
            conn.attach(srv.t)
            srv.negotiate()
            while conn.wait(LOOP_WAIT) >= 0 and srv.t.available() >= 0:
                ...                          # srv.t.read() while available() is 1
            conn.close()

Many connections: one Connection and one connection object per client, and one loop over
``wait_any()``, with the listener in the same wait. CPython only (MicroPython has
micropython/otelnet_port_mp.py). No recursion.
"""

import errno
import math
import select
import socket
import sys
import time

from otelnet import core

SEND_DEADLINE = 5.0  # the longest one send call may take, in seconds

# TCP keepalive: silence before the first probe, the time between unanswered probes, and how
# many go unanswered before the connection is dropped (Windows before 10 version 1703 always
# sends 10)
KEEPALIVE_IDLE = 60
KEEPALIVE_INTERVAL = 10
KEEPALIVE_COUNT = 3

ACCEPT_BACKOFF = 0.1  # the pause after a failed accept, in seconds
REFUSE_MAX = 8        # the most clients one refuse_waiting() turns away

# A connect still going on in the background (Windows reports WSAEWOULDBLOCK)
_IN_PROGRESS = (errno.EINPROGRESS, errno.EWOULDBLOCK, errno.EAGAIN, errno.EINTR, 10035)

# A failed send reports an error instead of raising SIGPIPE: the flag where the system has
# it; macOS has the socket option instead, which Python doesn't name (0x1022 there)
_SEND_FLAGS = getattr(socket, "MSG_NOSIGNAL", 0)
_SO_NOSIGPIPE = getattr(socket, "SO_NOSIGPIPE", 0x1022 if sys.platform == "darwin" else None)

# poll() where the system has it; Windows has select() only
_POLL = hasattr(select, "poll")
_WAIT_MAX_MS = 0x7FFFFFFF  # the longest one wait poll() takes

# What a wait is for
_FOR_INPUT = 0    # input, a client to accept, the peer's close or an error
_FOR_ROOM = 1     # room to send
_FOR_CONNECT = 2  # a connect that completes or fails


def _keepalive(sock):
    """Turn on TCP keepalive with OpenTelnet's timing."""
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
    if sys.platform == "win32":
        # On and its timing, on every Windows version
        sock.ioctl(socket.SIO_KEEPALIVE_VALS,
                   (1, KEEPALIVE_IDLE * 1000, KEEPALIVE_INTERVAL * 1000))
    else:
        # TCP_KEEPALIVE: the idle time's name on macOS
        idle = getattr(socket, "TCP_KEEPIDLE", getattr(socket, "TCP_KEEPALIVE", None))
        if idle is not None:
            sock.setsockopt(socket.IPPROTO_TCP, idle, KEEPALIVE_IDLE)
        if hasattr(socket, "TCP_KEEPINTVL"):
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPINTVL, KEEPALIVE_INTERVAL)
    # Python offers it where the running system has it (on Windows from 10 version 1703 on)
    if hasattr(socket, "TCP_KEEPCNT"):
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPCNT, KEEPALIVE_COUNT)


def _setup(sock):
    """A connected socket: non-blocking, no Nagle delay, urgent data in the stream,
    keepalive, no SIGPIPE."""
    sock.setblocking(False)
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    # A Synch's DM, sent as urgent data, is decoded in its place (not taken out of the
    # stream, leaving IAC to swallow the byte after it)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_OOBINLINE, 1)
    if _SEND_FLAGS == 0 and _SO_NOSIGPIPE is not None:
        sock.setsockopt(socket.SOL_SOCKET, _SO_NOSIGPIPE, 1)
    _keepalive(sock)


def _wait_ms(timeout):
    """timeout seconds as poll()'s milliseconds: rounded up (a wait never ends early), and no
    more than it takes."""
    return min(math.ceil(max(timeout, 0) * 1000), _WAIT_MAX_MS)


class _Waiter:
    """One socket's waits, with nothing made per wait: the select.poll() made here where the
    system has poll() (no descriptor, one system call a wait), select.select() on Windows
    (no descriptor either)."""

    def __init__(self, sock):
        self._sock = sock
        self._poll = None
        self._events = 0
        if _POLL:
            self._events = select.POLLIN
            self._poll = select.poll()
            self._poll.register(sock, self._events)

    def wait(self, what, timeout):
        """Wait until the socket has what `what` asks for (_FOR_INPUT, _FOR_ROOM or
        _FOR_CONNECT), or timeout seconds have passed. An error or the peer's close counts
        as ready; Python takes up a wait a signal cut short (PEP 475). Return 1 when ready,
        0 on timeout, ERR when the wait failed."""
        rc = core.ERR
        try:
            if self._poll is not None:
                events = select.POLLIN if what == _FOR_INPUT else select.POLLOUT
                if events != self._events:
                    self._poll.modify(self._sock, events)
                    self._events = events
                rc = 1 if self._poll.poll(_wait_ms(timeout)) else 0
            else:
                seconds = _wait_ms(timeout) / 1000
                if what == _FOR_INPUT:
                    found = select.select((self._sock,), (), (), seconds)
                elif what == _FOR_ROOM:
                    found = select.select((), (self._sock,), (), seconds)
                else:
                    # A failed connect is reported among the exceptions, not as writable.
                    # Only a connect looks there: unread urgent data is reported there too,
                    # and would end every wait
                    found = select.select((), (self._sock,), (self._sock,), seconds)
                rc = 1 if found[0] or found[1] or found[2] else 0
        except (OSError, ValueError):
            rc = core.ERR
        return rc


class Connection:
    """A connected socket: its I/O for the connection (recv, send), waiting, and closing."""

    def __init__(self, sock):
        _setup(sock)
        self.sock = sock
        self.t = None
        self.ready = False  # set by wait_any()
        self._waiter = _Waiter(sock)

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
            except (BlockingIOError, InterruptedError):
                out = b""
            except OSError:
                out = None
        return out

    def send(self, data):
        """Send all of data, waiting for room, until SEND_DEADLINE seconds have passed since
        the call began. True, or False on failure."""
        deadline = time.monotonic() + SEND_DEADLINE
        view = memoryview(data)
        ok = self.sock is not None
        while ok and len(view) > 0:
            try:
                view = view[self.sock.send(view, _SEND_FLAGS):]
            except (BlockingIOError, InterruptedError):
                # No room: wait for the peer to take some, within the call's deadline
                left = deadline - time.monotonic()
                ok = left > 0 and self._waiter.wait(_FOR_ROOM, left) >= 0
            except OSError:
                ok = False  # the peer is gone, or another error
        return ok

    def wait(self, timeout):
        """Wait until there is input, or timeout seconds have passed. Return 1 at once while
        the connection has input left to decode. Return 1 when input is waiting (or the peer
        closed or the socket failed: the next decoding call reports it), 0 on timeout, ERR
        when the wait failed."""
        rc = core.ERR
        if self.sock is not None:
            if self.t is not None and self.t.pending():
                rc = 1
            else:
                rc = self._waiter.wait(_FOR_INPUT, timeout)
        return rc

    def close(self):
        """End the attached connection (t.end()), close the socket. Safe to call twice."""
        if self.t is not None:
            self.t.end()
            self.t = None
        if self.sock is not None:
            self.sock.close()
            self.sock = None
            self._waiter = None


class Listener:
    """A listening socket: accept(), refuse_waiting(), and a place in wait_any()."""

    def __init__(self, sock):
        self.sock = sock
        self.t = None       # never a connection: wait_any() only asks its socket
        self.ready = False  # set by wait_any(): a client waits to be accepted
        self._waiter = _Waiter(sock)

    def port(self):
        """The TCP port it listens on."""
        return self.sock.getsockname()[1] if self.sock is not None else 0

    def accept(self, timeout):
        """Accept a client, waiting up to timeout seconds for one. Return a Connection, or
        None when none came or the accept failed (after ACCEPT_BACKOFF seconds, so a loop
        around it can't spin on an error that persists, such as running out of
        descriptors)."""
        conn = None
        failed = self.sock is None
        if not failed:
            ready = self._waiter.wait(_FOR_INPUT, timeout)
            failed = ready < 0
            if ready > 0:
                try:
                    sock, _ = self.sock.accept()
                    try:
                        conn = Connection(sock)
                    except OSError:
                        sock.close()
                        failed = True
                except (BlockingIOError, InterruptedError, ConnectionAbortedError,
                        ConnectionResetError):
                    pass  # the client left before it was accepted: none came
                except OSError:
                    failed = True
            if failed:
                time.sleep(ACCEPT_BACKOFF)
        return conn

    def refuse_waiting(self):
        """Close every client waiting to be accepted (up to REFUSE_MAX), without waiting.
        Return how many were turned away."""
        refused = 0
        more = self.sock is not None
        while more and refused < REFUSE_MAX:
            more = self._waiter.wait(_FOR_INPUT, 0) > 0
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
            self.sock.close()
            self.sock = None
            self._waiter = None


def listen(port, backlog=4):
    """Listen on port (0: any free one, Listener.port() says which) on every IPv4 address.
    Another process can't take the port meanwhile (SO_EXCLUSIVEADDRUSE on Windows), and a
    restarted server can listen again at once (SO_REUSEADDR elsewhere). Return a Listener,
    or None on failure."""
    listener = None
    sock = None
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        if sys.platform == "win32":
            # SO_REUSEADDR on Windows would let another process bind the same port
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        else:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(("0.0.0.0", port))
        sock.listen(backlog)
        sock.setblocking(False)
        listener = Listener(sock)
    except OSError:
        if sock is not None:
            sock.close()
    return listener


def _try_connect(info, deadline):
    """Connect to one address (a getaddrinfo() entry) before deadline: a Connection, or
    None (an address no socket can be made for, such as IPv6 where it is off, included)."""
    conn = None
    sock = None
    family, kind, proto, _, address = info
    try:
        sock = socket.socket(family, kind, proto)
        _setup(sock)
        err = sock.connect_ex(address)
        if err in _IN_PROGRESS:
            # Non-blocking: the connection completes in the background. It is checked at
            # least once (a deadline already passed: without waiting)
            ok = _Waiter(sock).wait(_FOR_CONNECT, deadline - time.monotonic()) > 0
            err = sock.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR) if ok else -1
        if err == 0:
            conn = Connection(sock)
    except (OSError, ValueError, OverflowError):
        conn = None
    if conn is None and sock is not None:
        sock.close()
    return conn


def connect(host, port, timeout):
    """Connect to host (a name, or an IPv4 or IPv6 address) on port, trying each of its
    addresses until one connects or timeout seconds have passed. Name resolution is the
    system's and is not bounded by timeout: the time counts once the name is resolved, and
    the first address is always tried. A timeout of 0 only checks: each address is tried
    once, without waiting, so only a connection made at once (loopback's can be) succeeds.
    Return a Connection, or None."""
    conn = None
    try:
        infos = socket.getaddrinfo(host, port, 0, socket.SOCK_STREAM, socket.IPPROTO_TCP)
    except (OSError, ValueError):
        infos = []  # no such name, or none can be (UnicodeError: a label over 63 characters)
    deadline = time.monotonic() + timeout
    first = True
    for info in infos:
        if conn is None and (first or timeout <= 0 or time.monotonic() < deadline):
            conn = _try_connect(info, deadline)
        first = False
    return conn


def wait_any(conns, timeout):
    """Wait until one of conns (Connections, Listeners, or None for an unused slot) has
    input, or timeout seconds have passed, and set each one's ready. Return at once for
    those whose connection has input left to decode. A Listener is ready when a client
    waits to be accepted. Return how many are ready (0 on timeout), or ERR when the wait
    failed. Each call makes one select.poll() (select.select()'s lists on Windows), which
    takes no descriptor."""
    rc = core.ERR
    ready = 0
    socks = []
    for c in conns:
        if c is not None:
            c.ready = c.sock is not None and c.t is not None and c.t.pending()
            ready += 1 if c.ready else 0
            if c.sock is not None:
                socks.append(c.sock)
    wait = 0 if ready > 0 else timeout
    try:
        if len(socks) == 0:
            # Nothing to wait on: an empty wait is a sleep
            time.sleep(max(wait, 0))
            found = ()
        elif _POLL:
            poller = select.poll()
            for sock in socks:
                poller.register(sock, select.POLLIN)
            found = [fd for fd, _ in poller.poll(_wait_ms(wait))]
        else:
            found = [s.fileno() for s in select.select(socks, (), (), _wait_ms(wait) / 1000)[0]]
        for c in conns:
            if c is not None and c.sock is not None and not c.ready and \
                    c.sock.fileno() in found:
                c.ready = True
                ready += 1
        rc = ready
    except (OSError, ValueError):
        rc = core.ERR
    return rc
