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
from otelnet import client as client_mod  # noqa: E402
from otelnet import opt_binary, opt_echo, opt_eor, opt_naws, opt_sga, opt_status, opt_tm  # noqa: E402
from otelnet import opt_charset, opt_comport, opt_environ, opt_lflow, opt_linemode  # noqa: E402
from otelnet import opt_tspeed, opt_ttype, opt_xdisploc  # noqa: E402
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


def test_output_is_gathered():
    c = Case(kind="bare")
    # A message: one send, not one per piece
    assert c.t.send_sb(200, b"abc") == core.OK
    assert c.fake.sends == 1
    assert c.sent() == bytes((IAC, SB, 200)) + b"abc" + bytes((IAC, SE))
    # 100 x 0xFF: 200 bytes to send, a full buffer and the rest
    c.fake.sends = 0
    assert c.t.write(b"\xff" * 100) == 100
    assert c.fake.sends == 2
    assert c.sent() == b"\xff" * 200
    # A long stretch with nothing to escape: one send, straight from the caller's data
    c.fake.sends = 0
    assert c.t.write(b"x" * 300) == 300
    assert c.fake.sends == 1
    assert c.sent() == b"x" * 300
    # What is gathered goes first, then the long stretch
    c.fake.sends = 0
    assert c.t.write(b"a\xff" + b"x" * 200) == 202
    assert c.fake.sends == 2
    assert c.sent() == b"a\xff\xff" + b"x" * 200
    # A message longer than the buffer: a full buffer and the rest
    c.fake.sends = 0
    assert c.t.send_sb(200, b"x" * 200) == core.OK
    assert c.fake.sends == 2
    assert c.sent() == bytes((IAC, SB, 200)) + b"x" * 200 + bytes((IAC, SE))
    # A send that fails leaves nothing gathered for the next message
    c.fake.sends = 0
    c.fake.fail_send_at = 2
    assert c.t.send_sb(200, b"x" * 200) == core.ERR
    c.fake.fail_send_at = 0
    c.fake.sends = 0
    c.sent()
    assert c.t.send_command(op.CMD_NOP) == core.OK
    assert c.fake.sends == 1
    assert c.sent() == bytes((IAC, op.CMD_NOP))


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


def test_read_into_text_input():
    c = Case()
    c.t.set_text_input(True)
    c.send(bytes((ord("a"), op.NVT_CR, IAC, DO, op.OPT_TM, op.NVT_LF, ord("b"))))
    buf = bytearray(16)
    assert c.t.read_into(buf) == 2
    assert bytes(buf[:2]) == b"a\n"
    assert c.sent() == b""
    assert c.t.read_into(buf) == 1
    assert c.sent() == bytes((IAC, WILL, op.OPT_TM))
    assert buf[0] == ord("b")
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
    # Our side of TTYPE needs its names; LINEMODE needs a state for either side.
    assert t.use(opt_ttype.option, None, core.POLICY_LOCAL) == core.ERR
    assert t.use(opt_linemode.option, None, core.POLICY_REMOTE) == core.ERR
    assert t.use(opt_eor.option, None, core.POLICY_LOCAL) == core.OK
    assert t.use(own2, None, core.POLICY_LOCAL) == core.ERR
    bare = Case(kind="bare")
    assert bare.t.use(opt_ttype.option, None, core.POLICY_REMOTE) == core.OK
    fake = Fake()
    refused = 0
    for args in ((256, 64, 4), (256, 4, 8)):
        try:
            server_mod.Server(fake.recv, fake.send, None, args[0], args[1], args[2])
        except ValueError:
            refused += 1
    for args in ((256, 64, 3), (256, 1, 8)):
        try:
            client_mod.Client(fake.recv, fake.send, None, args[0], args[1], args[2])
        except ValueError:
            refused += 1
    assert refused == 4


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
RANDOM_DIGEST = 0xE276AF71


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
        c.t.set_text_input((rnd % 4) == 1)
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


# ── Every option at once: cut payloads and random input ─────────────────────

ALL_SB = 128  # LINEMODE needs 92
ALL_CODES = (0, 1, 3, 5, 24, 25, 31, 32, 33, 34, 35, 36, 39, 42, 44)


def open_all_options(chunk, flush, server):
    """Every option OpenTelnet has, both sides (TIMING-MARK one-shot), on a fresh connection:
    a server (its own five keep their policies) or a bare one."""
    c = Case(chunk=chunk, flush=flush, kind="server_quiet" if server else "bare", sb_size=ALL_SB,
             slots=16)
    slc = [(0, 0)] * op.SLC_COUNT
    slc[2] = (op.SLC_VALUE | op.SLC_FLUSHOUT, 3)
    slc[7] = (op.SLC_CANTCHANGE, 4)
    slc[9] = (op.SLC_VALUE, 127)
    env = [opt_environ.Var(op.ENV_VAR, b"USER", b"joe"),
           opt_environ.Var(op.ENV_USERVAR, b"X\x01", b"\xff")]
    both = core.POLICY_LOCAL | core.POLICY_REMOTE
    options = (
        (opt_binary.option, None), (opt_echo.option, None), (opt_sga.option, None),
        (opt_status.option, None), (opt_tm.option, None),
        (opt_ttype.option, opt_ttype.State([b"XTERM", b"VT100"])), (opt_eor.option, None),
        (opt_naws.option, opt_naws.State()), (opt_tspeed.option, opt_tspeed.State(38400, 9600)),
        (opt_lflow.option, opt_lflow.State(op.LFLOW_RESTART_XON)),
        (opt_linemode.option, opt_linemode.State(op.LM_MODE_EDIT, slc)),
        (opt_xdisploc.option, opt_xdisploc.State(b"h:0")),
        (opt_environ.old_option, opt_environ.State(env)),
        (opt_environ.new_option, opt_environ.State(env)),
        (opt_charset.option, opt_charset.State([b"UTF-8", b"ISO-8859-1"])),
        (opt_comport.option, opt_comport.State()),
    )
    for option, state in options:
        # The server's own five are already registered: that use is refused.
        c.t.use(option, state, core.POLICY_ONE_SHOT if option is opt_tm.option else both)
    return c


CUTS = (
    (op.OPT_TTYPE, (0, 0x58, 0x54)),
    (op.OPT_TTYPE, (1,)),
    (op.OPT_TSPEED, (0,) + tuple(b"38400,9600")),
    (op.OPT_XDISPLOC, (0,) + tuple(b"h:0")),
    (op.OPT_LFLOW, (2,)),
    (op.OPT_NEW_ENVIRON, (0, 0, 0x55, 2, 1, 1, 0x6A, 3, 0x53, 1)),
    (op.OPT_NEW_ENVIRON, (1, 0, 0x55, 3)),
    (op.OPT_ENVIRON, (0, 3, 0x41, 0, 1, 0x42, 1, 0x43, 0)),
    (op.OPT_ENVIRON, (1, 1, 0x55)),
    (op.OPT_CHARSET, (1,) + tuple(b"[TTABLE ]") + (1,) + tuple(b";UTF-8")),
    (op.OPT_CHARSET, (2,) + tuple(b"UTF-8")),
    (op.OPT_CHARSET, (4, 1)),
    (op.OPT_LINEMODE, (1, 3)),
    (op.OPT_LINEMODE, (3, 3, 2, 3, 0, 3, 0, 31, 2, 5, 10, 0x82, 8)),
    (op.OPT_LINEMODE, (op.CMD_DO, 2, 0xFF, 0, 1)),
    (op.OPT_LINEMODE, (op.CMD_WILL, 2)),
    (op.OPT_COM_PORT, (1, 0, 0, 0x25, 0x80)),
    (op.OPT_COM_PORT, (0, 0x61)),
    (op.OPT_COM_PORT, (101, 0, 0, 0, 1)),
    (op.OPT_COM_PORT, (5, 7)),
    (op.OPT_COM_PORT, (109,)),
    (op.OPT_STATUS, (0, op.CMD_WILL, 1, op.CMD_DO, 240, 240, op.CMD_SB, 31, 0, 240, 240, 240)),
    (op.OPT_STATUS, (1,)),
    (op.OPT_NAWS, (0, 80, 0, 24)),
)


def put_sb(option, payload):
    out = bytearray((IAC, SB, option))
    for b in payload:
        out.append(b)
        if b == IAC:
            out.append(IAC)
    out += bytes((IAC, SE))
    return bytes(out)


def all_options_on(c):
    raw = bytearray()
    for code in ALL_CODES:
        raw += bytes((IAC, DO, code, IAC, WILL, code))
    assert c.decode(raw) is not None


def test_every_cut_payload():
    c = open_all_options(0, False, False)
    all_options_on(c)
    messages = 0
    for option, payload in CUTS:
        for cut in range(len(payload) + 1):
            assert c.decode(put_sb(option, payload[:cut])) == b""
            assert not c.t.ended and not c.t.pending()
            messages += 1
    assert messages > 100


def random_option_byte(rng):
    codes = (0, 1, 3, 5, 6, 24, 25, 31, 32, 33, 34, 35, 36, 39, 42, 44)
    r = rng.next() % 8
    if r == 0:
        b = IAC
    elif r == 1:
        b = op.CMD_EOF + (rng.next() % 20)
    elif r in (2, 3):
        b = codes[rng.next() % len(codes)]
    elif r == 4:
        b = rng.next() % 8
    else:
        b = rng.next() & 0xFF
    return b


RANDOM_ALL_DIGEST = 0xD8348FC4


def test_random_all_options():
    rng = XorShift32(88675123)
    digest = 2166136261
    for rnd in range(300):
        n = rng.next() % 800
        chunk = 1 + (rng.next() % (RX_SIZE + 20))
        c = open_all_options(chunk, (rnd % 2) == 0, (rnd % 3) == 0)
        c.send(bytes(random_option_byte(rng) for _ in range(n)))
        rc = c.t.available()
        while rc > 0 or (rc == 0 and c.fake.pos < len(c.fake.inp)):
            assert c.t._sb_len <= ALL_SB and not c.t._in_handler
            if rc > 0:
                b = c.t.read()
                assert b >= 0
                digest = fnv1a(digest, (b,))
            digest = fnv1a(digest, c.fake.out)
            digest = fnv1a(digest, "; ".join(c.events).encode())
            c.fake.out = bytearray()
            c.events = []
            rc = c.t.available()
        assert rc >= 0
        assert not c.t.pending()
    assert digest == RANDOM_ALL_DIGEST, "digest 0x%08X" % digest


# ── Options' state ───────────────────────────────────────────────────────────

def test_environ_swap_is_the_old_options_alone():
    c = Case(kind="bare")
    # One state for both, though each should have its own
    env = opt_environ.State([opt_environ.Var(op.ENV_VAR, b"USER", b"joe")])
    assert c.t.use(opt_environ.new_option, env, core.POLICY_LOCAL) == core.OK
    assert c.t.use(opt_environ.old_option, env, core.POLICY_LOCAL) == core.OK
    c.decode(bytes((IAC, DO, op.OPT_NEW_ENVIRON, IAC, DO, op.OPT_ENVIRON)))
    assert c.sent() == bytes((IAC, WILL, op.OPT_NEW_ENVIRON, IAC, WILL, op.OPT_ENVIRON))
    # A server that swaps VAR and VALUE (RFC 1571) asks with the old ENVIRON...
    c.decode(bytes((IAC, SB, op.OPT_ENVIRON, 1, 1)) + b"USER" + bytes((IAC, SE)))
    assert c.sent() == bytes((IAC, SB, op.OPT_ENVIRON, 0, 1)) + b"USER\x00joe" + bytes((IAC, SE))
    # ...and NEW-ENVIRON, whose codes never swap, is still answered with RFC 1572's
    c.decode(bytes((IAC, SB, op.OPT_NEW_ENVIRON, 1, IAC, SE)))
    assert c.sent() == \
        bytes((IAC, SB, op.OPT_NEW_ENVIRON, 0, 0)) + b"USER\x01joe" + bytes((IAC, SE))


# ── Python alone: values C's types can't hold ───────────────────────────────

def test_python_values_outside_a_byte_are_refused():
    # A byte the C takes as uint8_t: outside 0..255 the Python twin refuses it, never raises
    c = Case(kind="bare", sb_size=128)
    assert c.t.send_sb(256, b"x") == core.ERR
    assert c.t.send_sb(-1, b"x") == core.ERR
    assert c.sent() == b""
    assert c.t.use(opt_linemode.option, opt_linemode.State(), core.POLICY_LOCAL) == core.OK
    c.decode(bytes((IAC, DO, op.OPT_LINEMODE)))
    # A forward mask with every bit set (each 0xFF doubled inside the block)
    c.decode(bytes((IAC, SB, op.OPT_LINEMODE, DO, op.LM_FORWARDMASK)) + b"\xff\xff" * 32 +
             bytes((IAC, SE)))
    c.sent()
    assert opt_linemode.forwards(c.t, 65)
    assert not opt_linemode.forwards(c.t, -1)  # not the mask's last bit (character 255)
    assert not opt_linemode.forwards(c.t, 256)
    assert opt_linemode.set_slc(c.t, op.SLC_EC, op.SLC_VALUE, 256) == core.ERR
    assert opt_linemode.set_slc(c.t, op.SLC_EC, op.SLC_VALUE, 0x7F) == core.OK
    cli = Case(kind="client")
    assert cli.cli.send_key(256) == core.ERR
    assert cli.cli.send_key(-1) == core.ERR
    assert cli.sent() == b""
    srv = Case()
    srv.srv.map_ec_el(0x108, -1)  # taken as bytes, as C's uint8_t parameters take them
    assert srv.decode(bytes((IAC, op.CMD_EC, IAC, op.CMD_EL))) == b"\x08\xff"
    # A table of special characters that isn't SLC_COUNT long fails at once, not mid-negotiation
    try:
        opt_linemode.State(slc=[(0, 0)] * 3)
        raised = False
    except ValueError:
        raised = True
    assert raised


if __name__ == "__main__":
    sys.exit(1 if run_tests(globals()) else 0)
