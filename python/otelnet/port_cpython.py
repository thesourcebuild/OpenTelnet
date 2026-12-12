"""
OpenTelnet's CPython port: a connection's I/O over a socket, listening, accepting,
connecting, and waiting for input on one connection or many. The twin of
ports/socket/otelnet_socket.c, with the same rules:

- every socket is non-blocking, so receiving never waits: the session loop waits with
  ``Connection.wait()`` or ``wait_any()``, which return at once while the connection still
  has input to decode (``t.pending()``);
- a send waits for room, but gives up once the whole call has taken SEND_DEADLINE seconds,
  progress or not, so a client that stops reading ends its session;
- a connected socket has no Nagle delay (TCP_NODELAY) and has TCP keepalive (a peer that
  vanished is dropped). CPython ignores SIGPIPE, so a failed send is an error.

One connection at a time::

    # The longest one wait, in seconds: the loop gets back to its other work (timers, idle
    # timeouts, Ctrl+C on Windows) at least this often. The application's choice.
    LOOP_WAIT = 1.0

    listener = port_cpython.listen(2323)
    conn = listener.accept(LOOP_WAIT)    # None: nobody came (call again)
    srv = server.Server(conn.recv, conn.send)
    conn.attach(srv.t)
    srv.negotiate()
    while conn.wait(LOOP_WAIT) >= 0 and srv.t.available() >= 0:
        ...                              # srv.t.read() while available() is 1
    conn.close()

Many connections: one Connection and one connection object per client, and one loop over
``wait_any()``, with the listener in the same wait. CPython only (MicroPython has
micropython/otelnet_port_mp.py). No recursion.
"""

import errno
import selectors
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
    """A connected socket: non-blocking, no Nagle delay, keepalive."""
    sock.setblocking(False)
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    _keepalive(sock)


def _wait_sock(sock, events, timeout):
    """Wait until sock is readable (or writable), or timeout seconds have passed. An error or
    the peer's close counts as ready. Return 1 when ready, 0 on timeout, ERR when the wait
    failed."""
    rc = core.ERR
    try:
        with selectors.DefaultSelector() as sel:
            sel.register(sock, events)
            rc = 1 if sel.select(max(timeout, 0)) else 0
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
                view = view[self.sock.send(view):]
            except (BlockingIOError, InterruptedError):
                # No room: wait for the peer to take some, within the call's deadline
                left = deadline - time.monotonic()
                ok = left > 0 and _wait_sock(self.sock, selectors.EVENT_WRITE, left) >= 0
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
                rc = _wait_sock(self.sock, selectors.EVENT_READ, timeout)
        return rc

    def close(self):
        """End the attached connection (t.end()), close the socket. Safe to call twice."""
        if self.t is not None:
            self.t.end()
            self.t = None
        if self.sock is not None:
            self.sock.close()
            self.sock = None


class Listener:
    """A listening socket: accept(), refuse_waiting(), and a place in wait_any()."""

    def __init__(self, sock):
        self.sock = sock
        self.t = None       # never a connection: wait_any() only asks its socket
        self.ready = False  # set by wait_any(): a client waits to be accepted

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
            ready = _wait_sock(self.sock, selectors.EVENT_READ, timeout)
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
            more = _wait_sock(self.sock, selectors.EVENT_READ, 0) > 0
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
    None."""
    conn = None
    family, kind, proto, _, address = info
    sock = socket.socket(family, kind, proto)
    try:
        _setup(sock)
        err = sock.connect_ex(address)
        if err in _IN_PROGRESS:
            # Non-blocking: the connection completes in the background
            left = deadline - time.monotonic()
            ok = left > 0 and _wait_sock(sock, selectors.EVENT_WRITE, left) > 0
            err = sock.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR) if ok else -1
        if err == 0:
            conn = Connection(sock)
    except OSError:
        conn = None
    if conn is None:
        sock.close()
    return conn


def connect(host, port, timeout):
    """Connect to host (a name, or an IPv4 or IPv6 address) on port, trying each of its
    addresses until one connects or timeout seconds have passed. Name resolution is the
    system's and is not bounded by timeout. Return a Connection, or None."""
    conn = None
    deadline = time.monotonic() + timeout
    try:
        infos = socket.getaddrinfo(host, port, 0, socket.SOCK_STREAM, socket.IPPROTO_TCP)
    except OSError:
        infos = []
    for info in infos:
        if conn is None and time.monotonic() < deadline:
            conn = _try_connect(info, deadline)
    return conn


def wait_any(conns, timeout):
    """Wait until one of conns (Connections, Listeners, or None for an unused slot) has
    input, or timeout seconds have passed, and set each one's ready. Return at once for
    those whose connection has input left to decode. A Listener is ready when a client
    waits to be accepted. Return how many are ready (0 on timeout), or ERR when the wait
    failed."""
    rc = core.ERR
    ready = 0
    for c in conns:
        if c is not None:
            c.ready = c.sock is not None and c.t is not None and c.t.pending()
            ready += 1 if c.ready else 0
    try:
        with selectors.DefaultSelector() as sel:
            for c in conns:
                if c is not None and c.sock is not None:
                    sel.register(c.sock, selectors.EVENT_READ, c)
            if len(sel.get_map()) == 0:
                # Nothing to wait on: an empty wait is a sleep
                time.sleep(0 if ready > 0 else max(timeout, 0))
                found = []
            else:
                found = sel.select(0 if ready > 0 else max(timeout, 0))
            for key, _ in found:
                if not key.data.ready:
                    key.data.ready = True
                    ready += 1
        rc = ready
    except (OSError, ValueError):
        rc = core.ERR
    return rc
