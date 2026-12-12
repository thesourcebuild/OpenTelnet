"""
The procedural tests of the Python twin's core and server role: the same cases, under the
same names, as tests/test_otelnet_core.c. The byte-level cases are vectors (the JSON files
in tests/vectors, run by test_otelnet_vectors.py). Runs under pytest and MicroPython.
"""

import sys

_HERE = __file__.replace("\\", "/").rsplit("/", 1)[0] if "/" in __file__.replace("\\", "/") else "."
sys.path.insert(0, _HERE)

from harness import RX_SIZE, SB_SIZE, Case, Fake, run_tests  # noqa: E402
from otelnet import core  # noqa: E402
from otelnet import opcodes as op  # noqa: E402
from otelnet import opt_binary, opt_eor  # noqa: E402
from otelnet import server as server_mod  # noqa: E402

IAC = op.CMD_IAC
DO = op.CMD_DO
WILL = op.CMD_WILL
SB = op.CMD_SB
SE = op.CMD_SE
EC = op.CMD_EC
EL = op.CMD_EL


# ── Failures and the receive rule ────────────────────────────────────────────

def test_offer_send_failure_leaves_nothing_pending():
    c = Case(kind="server_quiet")
    c.fake.fail_send_at = 1
    assert c.srv.negotiate() == core.ERR
    c.fake.fail_send_at = 0
    c.decode(bytes((IAC, DO, op.OPT_ECHO)))
    assert c.sent() == bytes((IAC, WILL, op.OPT_ECHO))


def test_give_up_default_and_floor():
    c = Case()
    assert c.t._give_up == core.SB_GIVE_UP_DEFAULT
    c.t.set_sb_give_up(10)
    assert c.t._give_up == SB_SIZE


def test_full_buffer_is_decoded():
    c = Case()
    raw = bytes(ord("A") + (i % 26) for i in range(RX_SIZE + 10))
    assert c.decode(raw) == raw


def test_connection_gone_ends_the_input():
    c = Case()
    c.fake.gone = True
    c.send(b"a")
    assert c.t.available() == 1
    assert c.t.read() == ord("a")
    assert c.t.available() == core.ERR
    assert c.t.available() == core.ERR


def test_width_follows_the_input_sent_before_it():
    c = Case()
    c.decode(bytes((IAC, WILL, op.OPT_NAWS)))
    assert c.take_events() == "OPTION 31 remote on"
    c.send(bytes((ord("x"), IAC, SB, op.OPT_NAWS, 0, 90, 0, 40, IAC, SE)))
    assert c.t.available() == 1
    assert c.take_events() == ""
    assert c.t.pending()
    assert c.t.read() == ord("x")
    assert c.t.pending()
    assert c.t.available() == 0
    assert c.take_events() == "WINDOW 90 40"
    assert not c.t.pending()


def test_send_failure_is_reported():
    c = Case()
    c.fake.fail_send_at = 1
    assert c.t.write(b"a\xffb") == core.ERR
    assert c.t.send_command(op.CMD_NOP) == core.ERR


def test_decoder_send_failure_ends():
    c = Case()
    c.fake.fail_send_at = 1
    assert c.decode(bytes((IAC, DO, op.OPT_TTYPE, ord("a")))) is None
    assert c.t.available() == core.ERR


def test_request_failure_keeps_state():
    c = Case(kind="bare")
    c.t.use(opt_binary.option, None, core.POLICY_REMOTE)
    c.fake.fail_send_at = 1
    assert c.t.request_remote(op.OPT_BINARY, True) == core.ERR
    c.fake.fail_send_at = 0
    c.fake.sends = 0
    c.decode(bytes((IAC, WILL, op.OPT_BINARY)))
    assert c.sent() == bytes((IAC, DO, op.OPT_BINARY))


def test_recv_once_per_call():
    c = Case(chunk=1)
    c.send(b"abc")
    assert c.t.available() == 1
    assert c.fake.recvs == 1
    c.t.read()
    assert c.t.available() == 1
    assert c.fake.recvs == 2
    c.drain()
    c.fake.recvs = 0
    assert c.t.available() == 0
    assert c.fake.recvs == 1


def test_pending_never_true_without_progress():
    c = Case()
    assert c.decode(bytes((IAC, SB, op.OPT_NAWS, 0))) == b""
    assert not c.t.pending()


# ── The handler's rules and read_into ────────────────────────────────────────

def test_handler_guard():
    c = Case()
    c.mode = "read"
    assert c.decode(bytes((IAC, EC, ord("a")))) == b"a"
    assert c.inner == [core.ERR, core.ERR, core.ERR]


def test_end_inside_the_handler():
    c = Case()
    c.mode = "end"
    assert c.decode(bytes((IAC, EC, IAC, EL, ord("a")))) is None
    assert c.take_events() == "COMMAND EC"
    assert c.t.write(b"x") == core.ERR
    assert not c.t.pending()


def test_handler_changes_take_effect_next():
    c = Case()
    c.mode = "set_handler"
    c.decode(bytes((IAC, EC, IAC, EL)))
    assert c.calls == 1 + 1000
    c = Case()
    c.mode = "use"
    c.decode(bytes((IAC, EC, IAC, EL, IAC, DO, op.OPT_BINARY)))
    assert c.inner == [core.OK]
    assert c.sent() == bytes((IAC, WILL, op.OPT_BINARY))


def test_read_into_stops_before_control():
    c = Case()
    c.send(bytes((ord("a"), ord("b"), IAC, DO, op.OPT_TM, ord("c"), IAC, IAC, ord("d"))))
    buf = bytearray(16)
    assert c.t.read_into(buf) == 2
    assert c.sent() == b""
    assert c.t.pending()
    assert c.t.read_into(buf) == 3
    assert c.sent() == bytes((IAC, WILL, op.OPT_TM))
    assert bytes(buf[:3]) == b"c\xffd"
    assert not c.t.pending()


# ── Registration and init ────────────────────────────────────────────────────

def test_use_refusals():
    big = core.Option(201, 100)
    own = core.Option(202, 1)
    own2 = core.Option(203, 1)
    c = Case()
    t = c.t
    assert t.use(opt_binary.option, None, core.POLICY_LOCAL) == core.OK
    assert t.use(opt_binary.option, None, core.POLICY_LOCAL) == core.ERR
    assert t.use(big, None, core.POLICY_LOCAL) == core.ERR
    assert t.use(own, None, core.POLICY_ONE_SHOT) == core.ERR
    assert t.use(own, None, core.POLICY_LOCAL) == core.OK
    assert t.use(opt_eor.option, None, core.POLICY_LOCAL) == core.OK
    assert t.use(own2, None, core.POLICY_LOCAL) == core.ERR
    fake = Fake()
    refused = 0
    for args in ((256, 64, 4), (256, 4, 8)):
        try:
            server_mod.Server(fake.recv, fake.send, None, args[0], args[1], args[2])
        except ValueError:
            refused += 1
    assert refused == 2


def test_init_starts_clean():
    c = Case()
    c.t.end()
    assert c.t.init(c.fake.recv, c.fake.send, None, RX_SIZE, SB_SIZE, 8) == core.OK
    assert len(c.t._slots) == 0
    assert c.t._handler is None
    assert not c.t.ended
    c.decode(bytes((IAC, EC)))
    assert c.take_events() == ""


# ── Names and random input ───────────────────────────────────────────────────

def test_names():
    assert op.command_name(op.CMD_IAC) == "IAC"
    assert op.command_name(op.CMD_EOF) == "EOF"
    assert op.command_name(100) == op.UNASSIGNED
    assert op.option_name(op.OPT_NAWS) == "Negotiate About Window Size"
    assert op.option_name(49) == "FORWARD_X"
    assert op.option_name(139) == "TELOPT SSPI LOGON"
    assert op.option_name(255) == "Extended-Options-List"
    assert op.option_name(50) == op.UNASSIGNED
    assert op.slc_name(30) == "SLC_EEOL"
    assert op.slc_name(0) == op.UNASSIGNED
    assert op.auth_type_name(15) == "NTLM"
    assert op.auth_type_name(8) == op.UNASSIGNED
    assert op.encrypt_type_name(12) == "AES_CCM"
    assert op.encrypt_type_name(6) == op.UNASSIGNED
    assert core.warning_name(core.WARN_OUT_OF_TURN) == "OUT_OF_TURN"
    assert core.warning_name(99) == op.UNASSIGNED


class XorShift32:
    """The generator the C tests use too, so a seed gives the same stream."""

    def __init__(self, seed):
        self.s = seed

    def next(self):
        s = self.s
        s ^= (s << 13) & 0xFFFFFFFF
        s ^= s >> 17
        s ^= (s << 5) & 0xFFFFFFFF
        self.s = s
        return s


def random_byte(rng):
    """The same draws, in the same order, as random_byte() in the C test."""
    k = rng.next() % 8
    if k == 0:
        b = IAC
    elif k == 1:
        b = op.CMD_EOF + (rng.next() % 20)
    elif k == 2:
        b = rng.next() % 48
    else:
        b = rng.next() & 0xFF
    return b


# The digest of test_random_streams: C gives the same (tests/test_otelnet_core.c). A change
# to the protocol changes it in both; a difference between the two is a twin out of step.
RANDOM_DIGEST = 0xB54D7B5B


def fnv1a(h, data):
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def test_random_streams():
    rng = XorShift32(2463534242)
    total_raw = 0
    total_data = 0
    digest = 2166136261
    for rnd in range(400):
        n = rng.next() % 600
        chunk = 1 + (rng.next() % (RX_SIZE + 20))
        c = Case(chunk=chunk, flush=(rnd % 2) == 0,
                 kind="server" if (rnd % 3) != 0 else "server_quiet")
        c.send(bytes(random_byte(rng) for _ in range(n)))
        rc = c.t.available()
        while rc > 0 or (rc == 0 and c.fake.pos < len(c.fake.inp)):
            assert c.t._rx_len <= RX_SIZE and c.t._rx_pos <= c.t._rx_len
            assert c.t._state <= 4 and c.t._sb_len <= SB_SIZE and not c.t._in_handler
            if rc > 0:
                b = c.t.read()
                assert b >= 0
                digest = fnv1a(digest, (b,))
                total_data += 1
            digest = fnv1a(digest, c.fake.out)
            digest = fnv1a(digest, "; ".join(c.events).encode())
            c.fake.out = bytearray()
            c.events = []
            rc = c.t.available()
        assert rc >= 0
        assert not c.t.pending()
        total_raw += n
    assert total_data <= total_raw
    assert digest == RANDOM_DIGEST, "digest 0x%08X" % digest


if __name__ == "__main__":
    sys.exit(1 if run_tests(globals()) else 0)
