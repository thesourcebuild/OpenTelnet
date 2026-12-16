"""
The test harness shared by OpenTelnet's Python tests: a fake connection, the handler that
records events as text, and an application's read loop. The twin of
tests/harness.c, with the same event text. Runs on CPython and MicroPython.
"""

import sys

_HERE = __file__.replace("\\", "/").rsplit("/", 1)[0] if "/" in __file__.replace("\\", "/") else "."
if _HERE + "/../python" not in sys.path:
    sys.path.insert(0, _HERE + "/../python")

from otelnet import core  # noqa: E402
from otelnet import opcodes as op  # noqa: E402
from otelnet import opt_binary  # noqa: E402
from otelnet import opt_zmp  # noqa: E402
from otelnet import client as client_mod  # noqa: E402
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


def show(data):
    """Text as it is, but a space, '\\', ';', '=' and bytes outside 0x21..0x7E as \\xNN."""
    out = ""
    for b in data:
        if 0x20 < b < 0x7F and b not in (0x5C, 0x3B, 0x3D):
            out += chr(b)
        else:
            out += "\\x%02X" % b
    return out


_TEXT_EVENTS = {core.EV_TTYPE: "TTYPE", core.EV_XDISPLOC: "XDISPLOC", core.EV_CHARSET: "CHARSET"}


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
        if ev.status_count == 0:
            text = "STATUS 0/0"
        else:
            text = "STATUS %d/%d %s %d%s" % (ev.status_index, ev.status_count,
                                             op.command_name(ev.status_verb), ev.status_option,
                                             hexbytes(ev.status_sb))
    elif t in _TEXT_EVENTS:
        text = _TEXT_EVENTS[t] + " " + (show(ev.text) if len(ev.text) > 0 else "none")
    elif t == core.EV_TSPEED:
        text = "TSPEED %d %d" % (ev.tspeed_tx, ev.tspeed_rx)
    elif t == core.EV_ENVIRON:
        text = "ENV %d %s %d/%d" % (ev.env_option, "IS" if ev.env_cmd == op.SB_IS else "INFO",
                                    ev.env_index, ev.env_count)
        if ev.env_count > 0:
            text += " %s %s" % ("USERVAR" if ev.env_kind == op.ENV_USERVAR else "VAR",
                                show(ev.env_name))
            if ev.env_has_value:
                text += "=" + show(ev.env_value)
    elif t == core.EV_COMPORT:
        text = "COMPORT %d %d%s" % (ev.comport_command, ev.comport_value,
                                    " query" if ev.comport_query else "")
        if len(ev.comport_text) > 0:
            text += " " + show(ev.comport_text)
    elif t == core.EV_LINEMODE:
        if ev.linemode_what == op.LM_MODE:
            text = "LINEMODE MODE %d" % ev.linemode_mode
        elif ev.linemode_what == op.LM_SLC:
            text = "LINEMODE SLC %d %d %d" % (ev.linemode_function, ev.linemode_flags,
                                              ev.linemode_value)
        else:
            text = "LINEMODE FORWARDMASK " + ("on" if ev.linemode_forward else "off")
    elif t == core.EV_LFLOW:
        text = "LFLOW %d" % ev.lflow_mode
    elif t == core.EV_SB:
        text = "SB %d%s" % (ev.sb_option, hexbytes(ev.sb_data))
    elif t == core.EV_MSSP:
        text = "MSSP %d/%d %s=%s" % (ev.mssp_index, ev.mssp_count, show(ev.mssp_name),
                                     show(ev.mssp_value))
    elif t == core.EV_GMCP:
        text = "GMCP " + show(ev.gmcp_package)
        if len(ev.gmcp_data) > 0:
            text += " " + show(ev.gmcp_data)
    elif t == core.EV_ZMP:
        text = "ZMP %d" % ev.zmp_argc
        i = 0
        arg = opt_zmp.arg(ev, i)
        while arg is not None:
            text += " " + show(arg)
            i += 1
            arg = opt_zmp.arg(ev, i)
    elif t == core.EV_WARNING:
        text = "WARN %s %s" % (core.warning_name(ev.warning_code),
                               ev.warning_option if ev.warning_has_option else "-")
    return text


class Case:
    """A connection under test (kind "server", "server_quiet", "bare" or "client"), its fake
    peer and the events recorded."""

    def __init__(self, chunk=0, flush=False, kind="server", sb_size=0, slots=SLOTS):
        self.fake = Fake(chunk)
        self.events = []
        self.mode = "record"
        self.inner = []
        self.calls = 0
        fl = self.fake.flush if flush else None
        sb = sb_size if sb_size > 0 else SB_SIZE
        self.srv = None
        self.cli = None
        if kind == "bare":
            self.t = core.Telnet(self.fake.recv, self.fake.send, fl, RX_SIZE, sb, slots)
        elif kind == "client":
            self.cli = client_mod.Client(self.fake.recv, self.fake.send, fl, RX_SIZE, sb, slots)
            self.t = self.cli.t
        else:
            self.srv = server_mod.Server(self.fake.recv, self.fake.send, fl, RX_SIZE, sb, slots)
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
        """Read as an application does: the data, or None on ERR."""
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
