"""
The MicroPython port over loopback, in one process: the same cases, under the same names, as
tests/test_otelnet_socket.c, on MicroPython's unix port. OpenTelnet's server role on accepted
connections, its client role on connected ones. Not here: urgent data (the unix port names
neither MSG_OOB nor SO_OOBINLINE) and inheritance (MicroPython starts no programs).
"""

import sys
import time

_HERE = __file__.replace("\\", "/").rsplit("/", 1)[0] if "/" in __file__.replace("\\", "/") else "."
sys.path.insert(0, _HERE)
sys.path.insert(0, _HERE + "/../micropython")

if sys.implementation.name != "micropython":
    # The MicroPython port uses MicroPython's select and time: under pytest on CPython the
    # module is skipped before it is imported.
    import pytest  # noqa: E402

    pytest.skip("MicroPython only: run it on the unix port", allow_module_level=True)

from harness import run_tests  # noqa: E402
from otelnet import client as client_mod  # noqa: E402
from otelnet import core, opt_naws  # noqa: E402
from otelnet import server as server_mod  # noqa: E402
import otelnet_port_mp as port  # noqa: E402

# The ports tried for the listener (MicroPython can't say which port 0 picked)
FIRST_PORT = 23400
LAST_PORT = 23499


def _ms_since(start):
    return time.ticks_diff(time.ticks_ms(), start)


def _drain(t, conn, got, ended):
    """Read what one end has received; whether it has ended."""
    if conn.sock is not None and not ended:
        a = t.available()
        while a == 1:
            got.append(t.read())
            a = t.available()
        ended = a < 0
    return ended


class Pair:
    """One connection over loopback: OpenTelnet's server on the accepted end, its client on
    the connecting end, and what each has read."""

    def __init__(self, listener, width):
        self.events = []  # the server's window events and warnings
        self.s_got = bytearray()
        self.c_got = bytearray()
        self.s_ended = False
        self.c_ended = False
        self.cconn = port.connect("127.0.0.1", listener.port_number, 2000)
        self.sconn = listener.accept(2000)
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

    def pump(self, s_want, c_want, timeout_ms):
        """Read both ends until the server has s_want bytes and the client c_want, or
        timeout_ms has passed."""
        start = time.ticks_ms()
        done = False
        while not done:
            self.s_ended = _drain(self.srv.t, self.sconn, self.s_got, self.s_ended)
            self.c_ended = _drain(self.cli.t, self.cconn, self.c_got, self.c_ended)
            done = (len(self.s_got) >= s_want and len(self.c_got) >= c_want) or \
                _ms_since(start) >= timeout_ms
            if not done:
                time.sleep_ms(2)

    def settle(self, timeout_ms):
        """Read both ends for timeout_ms: the negotiation completes."""
        self.pump(1 << 30, 1 << 30, timeout_ms)

    def close(self):
        self.sconn.close()
        self.cconn.close()


def _listener():
    """A listener on the first free port of FIRST_PORT..LAST_PORT; its port_number says
    which."""
    listener = None
    number = FIRST_PORT
    while listener is None and number <= LAST_PORT:
        listener = port.listen(number, 4)
        if listener is not None:
            listener.port_number = number
        number += 1
    assert listener is not None
    return listener


def test_socket_data_both_ways():
    listener = _listener()
    p = Pair(listener, 80)
    assert p.cli.send_line(b"hello") == core.OK
    assert p.srv.t.write(b"world\r\n") == 7
    p.pump(7, 7, 2000)
    assert bytes(p.s_got) == b"hello\r\n"
    assert bytes(p.c_got) == b"world\r\n"
    # The window comes after the line, which the client sent before it heard DO NAWS
    p.settle(200)
    assert p.events == ["W80x24"], p.events
    p.close()
    listener.close()


def test_socket_peer_close_ends_the_input():
    listener = _listener()
    p = Pair(listener, 80)
    # Nothing left unread at the client: a close with unread input is a reset, which would
    # discard what the server hasn't read yet
    p.settle(200)
    assert p.cli.t.write(b"bye") == 3
    p.cconn.close()
    p.pump(1000, 0, 2000)
    assert bytes(p.s_got) == b"bye"
    assert p.s_ended
    assert p.srv.t.available() == core.ERR
    p.close()
    listener.close()


def test_socket_wait_pending_and_timeout():
    listener = _listener()
    p = Pair(listener, 80)
    p.settle(200)
    start = time.ticks_ms()
    assert p.sconn.wait(200) == 0
    assert _ms_since(start) >= 150
    assert p.cli.t.write(b"ab") == 2
    assert p.sconn.wait(2000) == 1
    assert p.srv.t.available() == 1  # 'a' found, not taken
    start = time.ticks_ms()
    assert p.sconn.wait(5000) == 1  # at once: input is decoded
    assert _ms_since(start) < 100
    assert p.srv.t.read() == ord("a")
    assert p.srv.t.available() == 1
    assert p.srv.t.read() == ord("b")
    assert p.srv.t.available() == 0
    assert p.sconn.wait(100) == 0
    p.close()
    listener.close()


def test_socket_connect_timeout():
    # TEST-NET-1 (RFC 5737) answers nothing: the timeout ends the attempt
    start = time.ticks_ms()
    assert port.connect("192.0.2.1", 9, 300) is None
    assert _ms_since(start) < 1500
    # A port nobody listens on
    closed = _listener()
    number = closed.port_number
    closed.close()
    start = time.ticks_ms()
    assert port.connect("127.0.0.1", number, 3000) is None
    assert _ms_since(start) < 3500
    # 0 only checks: an address that doesn't answer at once fails at once
    start = time.ticks_ms()
    assert port.connect("192.0.2.1", 9, 0) is None
    assert _ms_since(start) < 500


def test_socket_write_after_peer_closed():
    listener = _listener()
    p = Pair(listener, 80)
    p.settle(200)
    p.cconn.close()
    # The first sends may still be taken by the system; the peer's reset fails a later one
    rc = 1
    for _ in range(200):
        if rc >= 0:
            rc = p.srv.t.write(b"x")
            time.sleep_ms(10)
    assert rc == core.ERR
    p.close()
    listener.close()


def test_socket_send_deadline():
    listener = _listener()
    p = Pair(listener, 80)
    p.settle(200)
    big = b"x" * 65536
    rc = 0
    took = 0
    longest_ok = 0
    # The client never reads: the buffers fill, and the send that can't finish gives up once
    # the call has taken the deadline
    for _ in range(4096):
        if rc >= 0:
            start = time.ticks_ms()
            rc = p.srv.t.write(big)
            took = _ms_since(start)
            if rc >= 0 and took > longest_ok:
                longest_ok = took
    assert rc == core.ERR
    assert took + 50 >= port.SEND_DEADLINE_MS, took
    assert took < port.SEND_DEADLINE_MS + 1500, took
    assert longest_ok < port.SEND_DEADLINE_MS + 1500, longest_ok
    p.close()
    listener.close()


def test_socket_wait_any():
    listener = _listener()
    pairs = [Pair(listener, 80) for _ in range(3)]
    for p in pairs:
        p.settle(200)
    conns = [listener, pairs[0].sconn, pairs[1].sconn, pairs[2].sconn, None]
    assert port.wait_any(conns, 100) == 0
    # Input on one connection: only it is ready
    assert pairs[1].cli.t.write(b"q") == 1
    assert port.wait_any(conns, 2000) == 1
    assert [c.ready for c in conns[:4]] == [False, False, True, False]
    # Decoded but not taken on one, new input on another: both, at once. Each wait returns at
    # once (input is decoded); they are asked again until the new input has arrived
    assert pairs[1].srv.t.available() == 1
    assert pairs[2].cli.t.write(b"z") == 1
    begin = time.ticks_ms()
    found = 0
    slowest = 0
    while found != 2 and _ms_since(begin) < 2000:
        start = time.ticks_ms()
        found = port.wait_any(conns, 5000)
        slowest = max(slowest, _ms_since(start))
        if found != 2:
            time.sleep_ms(2)
    assert found == 2
    assert slowest < 100, slowest
    assert [c.ready for c in conns[1:4]] == [False, True, True]
    assert pairs[1].srv.t.read() == ord("q")
    pairs[2].pump(1, 0, 1000)
    assert bytes(pairs[2].s_got) == b"z"
    # A client waiting to be accepted: the listener is ready
    waiting = port.connect("127.0.0.1", listener.port_number, 2000)
    assert waiting is not None
    assert port.wait_any(conns, 2000) == 1
    assert listener.ready
    extra = listener.accept(1000)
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
        p.settle(200)
    # Each server heard only its own client's window
    for i in range(3):
        assert pairs[i].events == ["W%dx24" % widths[i]], pairs[i].events
    # One client goes; the others go on both ways
    pairs[1].cconn.close()
    assert pairs[0].cli.t.write(b"a0") == 2
    assert pairs[2].cli.t.write(b"a2") == 2
    assert pairs[0].srv.t.write(b"b0") == 2
    assert pairs[2].srv.t.write(b"b2") == 2
    pairs[1].pump(1000, 0, 1000)
    pairs[0].pump(2, 2, 2000)
    pairs[2].pump(2, 2, 2000)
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
    clients = [port.connect("127.0.0.1", listener.port_number, 2000) for _ in range(2)]
    assert None not in clients
    time.sleep_ms(100)
    assert listener.refuse_waiting() == 2
    # Each turned-away client sees its connection closed
    for conn in clients:
        cli = client_mod.Client(conn.recv, conn.send)
        conn.attach(cli.t)
        start = time.ticks_ms()
        a = 0
        while a >= 0 and _ms_since(start) < 2000:
            conn.wait(50)
            a = cli.t.available()
        assert a == core.ERR
        conn.close()
    listener.close()


def _raw(sock, timeout_ms):
    """The bytes that reach sock within timeout_ms, undecoded."""
    got = bytearray()
    start = time.ticks_ms()
    while len(got) == 0 and _ms_since(start) < timeout_ms:
        try:
            got += sock.recv(64)
        except OSError:
            time.sleep_ms(5)
    return bytes(got)


def test_mp_keepalive_probes_a_silent_peer():
    idle = port.KEEPALIVE_IDLE_MS
    interval = port.KEEPALIVE_INTERVAL_MS
    port.KEEPALIVE_IDLE_MS = 200
    port.KEEPALIVE_INTERVAL_MS = 100
    try:
        listener = _listener()
        p = Pair(listener, 80)
        p.settle(100)
        # Silent for longer than the idle time: the wait sends IAC NOP
        time.sleep_ms(250)
        assert p.sconn.wait(0) == 0
        assert _raw(p.cconn.sock, 1000) == b"\xff\xf1"
        # Still silent: again after the interval, and not before
        assert p.sconn.wait(0) == 0
        assert _raw(p.cconn.sock, 50) == b""
        time.sleep_ms(120)
        assert p.sconn.wait(0) == 0
        assert _raw(p.cconn.sock, 1000) == b"\xff\xf1"
        # Input starts the idle time again
        assert p.cli.t.write(b"k") == 1
        p.pump(1, 0, 1000)
        time.sleep_ms(120)
        assert p.sconn.wait(0) == 0
        assert _raw(p.cconn.sock, 50) == b""
        p.close()
        listener.close()
    finally:
        port.KEEPALIVE_IDLE_MS = idle
        port.KEEPALIVE_INTERVAL_MS = interval


def _fill(sock):
    """Send on sock, past OpenTelnet, until neither it nor its peer (which doesn't read) has
    room left."""
    chunk = b"x" * 4096
    sent = 1
    while sent > 0:
        sent = 0
        more = True
        while more:
            try:
                n = sock.send(chunk)
            except OSError:
                n = 0
            sent += n
            more = n > 0
        time.sleep_ms(20)


def test_mp_keepalive_probe_never_waits():
    idle = port.KEEPALIVE_IDLE_MS
    interval = port.KEEPALIVE_INTERVAL_MS
    port.KEEPALIVE_IDLE_MS = 200
    port.KEEPALIVE_INTERVAL_MS = 100
    try:
        listener = _listener()
        p = Pair(listener, 80)
        p.settle(100)
        # Silent for longer than the idle time, and no room for the probe (the client never
        # reads): it isn't sent, the wait doesn't wait for room (it would hold every other
        # session), and the connection goes on
        _fill(p.sconn.sock)
        time.sleep_ms(250)
        _fill(p.sconn.sock)  # what was taken meanwhile
        start = time.ticks_ms()
        assert p.sconn.wait(0) == 0
        assert _ms_since(start) < 100
        assert port.wait_any([p.sconn], 0) == 0
        assert _ms_since(start) < 100
        assert p.srv.t.available() == 0
        p.close()
        listener.close()
    finally:
        port.KEEPALIVE_IDLE_MS = idle
        port.KEEPALIVE_INTERVAL_MS = interval


def test_mp_wait_allocates_nothing():
    import micropython

    listener = _listener()
    p = Pair(listener, 80)
    p.settle(100)
    # The first wait of each poller allocates its result tuple (ipoll()), once
    assert p.sconn.wait(0) == 0
    assert listener.accept(0) is None
    # The session loop waits on every pass: on a board that must not churn the heap
    micropython.heap_lock()
    try:
        rc_conn = p.sconn.wait(0)
        rc_listener = listener.accept(0)
    finally:
        micropython.heap_unlock()
    assert rc_conn == 0
    assert rc_listener is None
    p.close()
    listener.close()


if __name__ == "__main__":
    sys.exit(1 if run_tests(globals()) else 0)
