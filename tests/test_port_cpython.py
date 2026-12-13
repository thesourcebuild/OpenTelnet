"""
The CPython port over loopback, in one process: the same cases, under the same names, as
tests/test_otelnet_socket.c, and the cpython_ ones of its own. OpenTelnet's server role on
accepted connections, its client role on connected ones. Runs under pytest and as a script.
CPython only.
"""

import socket
import sys
import time

_HERE = __file__.replace("\\", "/").rsplit("/", 1)[0] if "/" in __file__.replace("\\", "/") else "."
sys.path.insert(0, _HERE)

from harness import run_tests  # noqa: E402
from otelnet import client as client_mod  # noqa: E402
from otelnet import core, opt_naws, port_cpython  # noqa: E402
from otelnet import server as server_mod  # noqa: E402


class Pair:
    """One connection over loopback: OpenTelnet's server on the accepted end, its client on
    the connecting end, and what each has read."""

    def __init__(self, listener, width):
        self.events = []  # the server's window events and warnings
        self.s_got = bytearray()
        self.c_got = bytearray()
        self.s_ended = False
        self.c_ended = False
        self.cconn = port_cpython.connect("127.0.0.1", listener.port(), 2.0)
        self.sconn = listener.accept(2.0)
        assert self.cconn is not None and self.sconn is not None
        self.srv = server_mod.Server(self.sconn.recv, self.sconn.send)
        self.sconn.attach(self.srv.t)
        self.srv.t.set_handler(self._record)
        self.cli = client_mod.Client(self.cconn.recv, self.cconn.send)
        self.cconn.attach(self.cli.t)
        assert self.cli.t.use(opt_naws.option, opt_naws.State(), core.POLICY_LOCAL) == core.OK
        assert self.cli.set_window(width, 24) == core.OK
        assert self.srv.negotiate() == core.OK
        assert self.cli.negotiate() == core.OK

    def _record(self, t, ev):
        if ev.type == core.EV_WINDOW:
            self.events.append("W%dx%d" % (ev.window_width, ev.window_height))
        elif ev.type == core.EV_WARNING:
            self.events.append("warning %d" % ev.warning_code)

    def pump(self, s_want, c_want, timeout):
        """Read both ends until the server has s_want bytes and the client c_want, or timeout
        seconds have passed."""
        end = time.monotonic() + timeout
        done = False
        while not done:
            self.s_ended = _drain(self.srv.t, self.sconn, self.s_got, self.s_ended)
            self.c_ended = _drain(self.cli.t, self.cconn, self.c_got, self.c_ended)
            done = (len(self.s_got) >= s_want and len(self.c_got) >= c_want) or \
                time.monotonic() >= end
            if not done:
                time.sleep(0.002)

    def settle(self, timeout):
        """Read both ends for timeout seconds: the negotiation completes."""
        self.pump(1 << 30, 1 << 30, timeout)

    def close(self):
        self.sconn.close()
        self.cconn.close()


def _drain(t, conn, got, ended):
    """Read what one end has received; whether it has ended."""
    if conn.sock is not None and not ended:
        a = t.available()
        while a == 1:
            got.append(t.read())
            a = t.available()
        ended = a < 0
    return ended


def _listener():
    listener = port_cpython.listen(0, 4)
    assert listener is not None and listener.port() != 0
    return listener


def test_socket_data_both_ways():
    listener = _listener()
    p = Pair(listener, 80)
    assert p.cli.send_line(b"hello") == core.OK
    assert p.srv.t.write(b"world\r\n") == 7
    p.pump(7, 7, 2.0)
    assert bytes(p.s_got) == b"hello\r\n"
    assert bytes(p.c_got) == b"world\r\n"
    # The window comes after the line, which the client sent before it heard DO NAWS
    p.settle(0.2)
    assert p.events == ["W80x24"], p.events
    p.close()
    listener.close()


def test_socket_peer_close_ends_the_input():
    listener = _listener()
    p = Pair(listener, 80)
    # Nothing left unread at the client: a close with unread input is a reset, which would
    # discard what the server hasn't read yet
    p.settle(0.2)
    assert p.cli.t.write(b"bye") == 3
    p.cconn.close()
    p.pump(1000, 0, 2.0)
    assert bytes(p.s_got) == b"bye"
    assert p.s_ended
    assert p.srv.t.available() == core.ERR
    p.close()
    listener.close()


def test_socket_wait_pending_and_timeout():
    listener = _listener()
    p = Pair(listener, 80)
    p.settle(0.2)
    start = time.monotonic()
    assert p.sconn.wait(0.2) == 0
    assert time.monotonic() - start >= 0.15
    assert p.cli.t.write(b"ab") == 2
    assert p.sconn.wait(2.0) == 1
    assert p.srv.t.available() == 1  # 'a' found, not taken
    start = time.monotonic()
    assert p.sconn.wait(5.0) == 1  # at once: input is decoded
    assert time.monotonic() - start < 0.1
    assert p.srv.t.read() == ord("a")
    assert p.srv.t.available() == 1
    assert p.srv.t.read() == ord("b")
    assert p.srv.t.available() == 0
    assert p.sconn.wait(0.1) == 0
    p.close()
    listener.close()


def test_socket_connect_timeout():
    # TEST-NET-1 (RFC 5737) answers nothing: the timeout ends the attempt
    start = time.monotonic()
    assert port_cpython.connect("192.0.2.1", 9, 0.3) is None
    assert time.monotonic() - start < 1.5
    # A port nobody listens on
    closed = _listener()
    port = closed.port()
    closed.close()
    start = time.monotonic()
    assert port_cpython.connect("127.0.0.1", port, 3.0) is None
    assert time.monotonic() - start < 3.5
    # 0 only checks: an address that doesn't answer at once fails at once
    start = time.monotonic()
    assert port_cpython.connect("192.0.2.1", 9, 0) is None
    assert time.monotonic() - start < 0.5


def test_socket_write_after_peer_closed():
    listener = _listener()
    p = Pair(listener, 80)
    p.settle(0.2)
    p.cconn.close()
    # The first sends may still be taken by the system; the peer's reset fails a later one
    rc = 1
    for _ in range(200):
        if rc >= 0:
            rc = p.srv.t.write(b"x")
            time.sleep(0.01)
    assert rc == core.ERR
    p.close()
    listener.close()


def test_socket_send_deadline():
    listener = _listener()
    p = Pair(listener, 80)
    p.settle(0.2)
    big = b"x" * 65536
    rc = 0
    took = 0.0
    longest_ok = 0.0
    # The client never reads: the buffers fill, and the send that can't finish gives up once
    # the call has taken the deadline
    for _ in range(4096):
        if rc >= 0:
            start = time.monotonic()
            rc = p.srv.t.write(big)
            took = time.monotonic() - start
            if rc >= 0:
                longest_ok = max(longest_ok, took)
    assert rc == core.ERR
    assert took + 0.05 >= port_cpython.SEND_DEADLINE, took
    assert took < port_cpython.SEND_DEADLINE + 1.5, took
    assert longest_ok < port_cpython.SEND_DEADLINE + 1.5, longest_ok
    p.close()
    listener.close()


def test_socket_wait_any():
    listener = _listener()
    pairs = [Pair(listener, 80) for _ in range(3)]
    for p in pairs:
        p.settle(0.2)
    conns = [listener, pairs[0].sconn, pairs[1].sconn, pairs[2].sconn, None]
    assert port_cpython.wait_any(conns, 0.1) == 0
    # Input on one connection: only it is ready
    assert pairs[1].cli.t.write(b"q") == 1
    assert port_cpython.wait_any(conns, 2.0) == 1
    assert [c.ready for c in conns[:4]] == [False, False, True, False]
    # Decoded but not taken on one, new input on another: both, at once. Each wait returns at
    # once (input is decoded); they are asked again until the new input has arrived
    assert pairs[1].srv.t.available() == 1
    assert pairs[2].cli.t.write(b"z") == 1
    end = time.monotonic() + 2.0
    found = 0
    slowest = 0.0
    while found != 2 and time.monotonic() < end:
        start = time.monotonic()
        found = port_cpython.wait_any(conns, 5.0)
        slowest = max(slowest, time.monotonic() - start)
        if found != 2:
            time.sleep(0.002)
    assert found == 2
    assert slowest < 0.1, slowest
    assert [c.ready for c in conns[1:4]] == [False, True, True]
    assert pairs[1].srv.t.read() == ord("q")
    pairs[2].pump(1, 0, 1.0)
    assert bytes(pairs[2].s_got) == b"z"
    # A client waiting to be accepted: the listener is ready
    waiting = port_cpython.connect("127.0.0.1", listener.port(), 2.0)
    assert waiting is not None
    assert port_cpython.wait_any(conns, 2.0) == 1
    assert listener.ready
    extra = listener.accept(1.0)
    assert extra is not None
    extra.close()
    waiting.close()
    for p in pairs:
        p.close()
    listener.close()


def test_socket_connections_are_independent():
    listener = _listener()
    widths = (81, 82, 83)
    pairs = [Pair(listener, w) for w in widths]
    for p in pairs:
        p.settle(0.2)
    # Each server heard only its own client's window
    for p, w in zip(pairs, widths):
        assert p.events == ["W%dx24" % w], p.events
    # One client goes; the others go on both ways
    pairs[1].cconn.close()
    assert pairs[0].cli.t.write(b"a0") == 2
    assert pairs[2].cli.t.write(b"a2") == 2
    assert pairs[0].srv.t.write(b"b0") == 2
    assert pairs[2].srv.t.write(b"b2") == 2
    pairs[1].pump(1000, 0, 1.0)
    pairs[0].pump(2, 2, 2.0)
    pairs[2].pump(2, 2, 2.0)
    assert pairs[1].s_ended
    assert bytes(pairs[0].s_got) == b"a0" and bytes(pairs[0].c_got) == b"b0"
    assert bytes(pairs[2].s_got) == b"a2" and bytes(pairs[2].c_got) == b"b2"
    assert not pairs[0].s_ended and not pairs[2].s_ended
    for p in pairs:
        p.close()
    listener.close()


def test_socket_refuse_waiting():
    listener = _listener()
    assert listener.refuse_waiting() == 0
    clients = [port_cpython.connect("127.0.0.1", listener.port(), 2.0) for _ in range(2)]
    assert None not in clients
    time.sleep(0.1)
    assert listener.refuse_waiting() == 2
    # Each turned-away client sees its connection closed
    for conn in clients:
        cli = client_mod.Client(conn.recv, conn.send)
        conn.attach(cli.t)
        end = time.monotonic() + 2.0
        a = 0
        while a >= 0 and time.monotonic() < end:
            conn.wait(0.05)
            a = cli.t.available()
        assert a == core.ERR
        conn.close()
    listener.close()


def test_socket_urgent_data_stays_in_the_stream():
    listener = _listener()
    p = Pair(listener, 80)
    p.settle(0.2)
    p.events = []
    # A Synch (RFC 854): IAC in the stream, DM as urgent data, then data. Taken out of the
    # stream, the DM would leave IAC 'a': a warning, and the 'a' lost
    assert p.cconn.sock.send(b"\xff") == 1
    assert p.cconn.sock.send(b"\xf2", socket.MSG_OOB) == 1
    assert p.cconn.sock.send(b"a") == 1
    p.pump(1, 0, 2.0)
    assert bytes(p.s_got) == b"a"
    assert p.events == [], p.events
    # All of it read: the waits time out
    assert p.sconn.wait(0.1) == 0
    assert port_cpython.wait_any([p.sconn], 0.1) == 0
    # Urgent data left unread out of the stream (SO_OOBINLINE off) wakes no wait either:
    # Windows reports it among the exceptions, where only a connect looks
    p.sconn.sock.setsockopt(socket.SOL_SOCKET, socket.SO_OOBINLINE, 0)
    assert p.cconn.sock.send(b"\xf2", socket.MSG_OOB) == 1
    time.sleep(0.05)
    assert p.sconn.wait(0.1) == 0
    assert port_cpython.wait_any([p.sconn], 0.1) == 0
    p.close()
    listener.close()


def test_socket_is_not_inherited():
    listener = _listener()
    p = Pair(listener, 80)
    # A program the process starts gets none of them (Python's default, PEP 446)
    assert not listener.sock.get_inheritable()
    assert not p.sconn.sock.get_inheritable()
    assert not p.cconn.sock.get_inheritable()
    p.close()
    listener.close()


def test_cpython_connect_skips_an_address_it_cannot_open():
    listener = _listener()
    resolve = socket.getaddrinfo

    def with_a_bad_family(host, port, *args):
        # An address no socket can be made for (as IPv6 where it is off), then the real ones
        return [(1234, socket.SOCK_STREAM, 0, "", (host, port))] + resolve(host, port, *args)

    socket.getaddrinfo = with_a_bad_family
    try:
        conn = port_cpython.connect("127.0.0.1", listener.port(), 2.0)
    finally:
        socket.getaddrinfo = resolve
    assert conn is not None
    conn.close()
    # A name that can't be one (a label over 63 characters: UnicodeError) is no connection
    assert port_cpython.connect("a" * 64 + ".example", 23, 0.3) is None
    listener.close()


if __name__ == "__main__":
    sys.exit(1 if run_tests(globals()) else 0)
