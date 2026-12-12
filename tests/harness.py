"""
The test harness shared by OpenTelnet's Python tests: a fake connection, the handler that
records events as text, and the read loop OpenLibCLI's engine uses. The twin of
tests/harness.c, with the same event text. Runs on CPython and MicroPython.
"""

import sys

_HERE = __file__.replace("\\", "/").rsplit("/", 1)[0] if "/" in __file__.replace("\\", "/") else "."
if _HERE + "/../python" not in sys.path:
    sys.path.insert(0, _HERE + "/../python")

from otelnet import core  # noqa: E402
from otelnet import opcodes as op  # noqa: E402
from otelnet import opt_binary  # noqa: E402
from otelnet import server as server_mod  # noqa: E402

HERE = _HERE
RX_SIZE = 256
SB_SIZE = 64
SLOTS = 8
OFFER = bytes((op.CMD_IAC, op.CMD_WILL, op.OPT_ECHO, op.CMD_IAC, op.CMD_WILL, op.OPT_SGA,
               op.CMD_IAC, op.CMD_DO, op.OPT_NAWS))


class Fake:
    """The peer: its bytes in pieces of at most chunk, what OpenTelnet sent, flushes."""

    def __init__(self, chunk=0):
        self.inp = bytearray()
        self.pos = 0
        self.chunk = chunk if chunk > 0 else 1 << 30
        self.gone = False
        self.fail_send_at = 0
        self.sends = 0
        self.recvs = 0
        self.out = bytearray()
        self.flushes = 0

    def recv(self, max_len):
        self.recvs += 1
        n = min(len(self.inp) - self.pos, max_len, self.chunk)
        if n > 0:
            data = bytes(self.inp[self.pos:self.pos + n])
            self.pos += n
            return data
        return None if self.gone else b""

    def send(self, data):
        self.sends += 1
        if self.fail_send_at != 0 and self.sends >= self.fail_send_at:
            return False
        self.out += bytes(data)
        return True

    def flush(self):
        self.flushes += 1
        return True


def hexbytes(data):
    return "".join(" %02X" % b for b in data)


def describe(ev):
    """One event as text, as tests/harness.c writes it."""
    t = ev.type
    text = "EVENT %d" % t
    if t == core.EV_WINDOW:
        text = "WINDOW %d %d" % (ev.window_width, ev.window_height)
    elif t == core.EV_COMMAND:
        text = "COMMAND " + op.command_name(ev.command)
    elif t == core.EV_OPTION:
        text = "OPTION %d %s %s%s" % (ev.option_code, "local" if ev.option_local else "remote",
                                      "on" if ev.option_on else "off",
                                      " refused" if ev.option_refused else "")
    elif t == core.EV_EOR:
        text = "EOR"
    elif t == core.EV_TIMING_MARK:
        text = "TM " + ("will" if ev.timing_mark_will else "wont")
    elif t == core.EV_STATUS:
        text = "STATUS %s %d%s" % (op.command_name(ev.status_verb), ev.status_option,
                                   hexbytes(ev.status_sb))
    elif t == core.EV_SB:
        text = "SB %d%s" % (ev.sb_option, hexbytes(ev.sb_data))
    elif t == core.EV_WARNING:
        text = "WARN %s %d" % (core.warning_name(ev.warning_code), ev.warning_option)
    return text


class Case:
    """A connection under test (kind "server", "server_quiet" or "bare"), its fake peer and
    the events recorded."""

    def __init__(self, chunk=0, flush=False, kind="server"):
        self.fake = Fake(chunk)
        self.events = []
        self.mode = "record"
        self.inner = []
        self.calls = 0
        fl = self.fake.flush if flush else None
        if kind == "bare":
            self.srv = None
            self.t = core.Telnet(self.fake.recv, self.fake.send, fl, RX_SIZE, SB_SIZE, SLOTS)
        else:
            self.srv = server_mod.Server(self.fake.recv, self.fake.send, fl, RX_SIZE, SB_SIZE,
                                         SLOTS)
            self.t = self.srv.t
        self.t.set_handler(self.handler)
        if kind == "server":
            assert self.srv.negotiate() == core.OK
            assert bytes(self.fake.out) == OFFER
            self.fake.out = bytearray()

    def handler(self, t, ev):
        self.calls += 1
        self.events.append(describe(ev))
        if self.mode == "read":
            buf = bytearray(4)
            self.inner = [t.available(), t.read(), t.read_into(buf)]
        elif self.mode == "end":
            t.end()
        elif self.mode == "set_handler":
            t.set_handler(self.quiet)
        elif self.mode == "use":
            self.inner = [t.use(opt_binary.option, None, core.POLICY_LOCAL | core.POLICY_REMOTE)]
            self.mode = "record"

    def quiet(self, t, ev):
        self.calls += 1000
        self.events.append(describe(ev))

    def send(self, raw):
        self.fake.inp += bytes(raw)

    def drain(self):
        """Read as OpenLibCLI's engine does: the data, or None on ERR."""
        out = bytearray()
        rc = self.t.available()
        while rc > 0 or (rc == 0 and self.t.pending()) or \
                (rc == 0 and self.fake.pos < len(self.fake.inp)):
            if rc > 0:
                b = self.t.read()
                assert b >= 0
                out.append(b)
            rc = self.t.available()
        return None if rc < 0 else bytes(out)

    def decode(self, raw):
        self.send(raw)
        return self.drain()

    def sent(self):
        out = bytes(self.fake.out)
        self.fake.out = bytearray()
        return out

    def take_events(self):
        text = "; ".join(self.events)
        self.events = []
        return text


def run_tests(namespace):
    """Run every test_* function of a module's globals; the number of failures."""
    failed = 0
    count = 0
    for name in sorted(namespace):
        fn = namespace[name]
        if name.startswith("test_") and callable(fn):
            count += 1
            try:
                fn()
                print("  PASS: " + name)
            except AssertionError as e:
                failed += 1
                print("  FAIL: " + name + " " + str(e))
    print("%d tests, %d failures" % (count, failed))
    return failed
