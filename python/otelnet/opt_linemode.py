"""
The LINEMODE option (RFC 1184). The twin of src/otelnet_opt_linemode.c: a server registers
it with POLICY_REMOTE, a client with POLICY_LOCAL, each with a State; TOGGLE-FLOW-CONTROL is
requested with it, when registered.

- MODE: the server asks (set_mode(), or State.mode as LINEMODE turns on) and switches on the
  client's acknowledgement; the client takes a new mode, acknowledges it and ignores
  acknowledgements. Each change is an EV_LINEMODE event (MODE).
- SLC: as LINEMODE turns on, the client sends all its characters, NOSUPPORT ones included,
  or asks for the server's ("0 DEFAULT 0"). The server starts each function it has a
  character for at NOSUPPORT (RFC 1184, 3) until the client asks for it or sets it. Each
  side answers by RFC 1184's rules; an acknowledgement is never answered, and the client
  takes every one, so a change both sides make at once settles on the client's. A function
  marked DEFAULT, or every one when State.slc is None, agrees to the other side's
  character; NOSUPPORT refuses it. SYNCH and AO are always NOSUPPORT. Each change is an
  event (SLC).
- FORWARDMASK: the server sends one; the client agrees; forwards() tells when to send.
- Signals: with TRAPSIG, trap() maps the client's characters for IP, BRK, AYT, ABORT, EOF
  and SUSP to their commands.
"""

from otelnet import core
from otelnet import opcodes as op

MODE_KNOWN = op.LM_MODE_EDIT | op.LM_MODE_TRAPSIG | op.LM_MODE_SOFT_TAB | op.LM_MODE_LIT_ECHO
FORWARDMASK_SIZE = 32
_SETTING = op.SLC_LEVELBITS | op.SLC_FLUSHIN | op.SLC_FLUSHOUT
_TRAPS = (
    (op.SLC_IP, op.CMD_IP), (op.SLC_BRK, op.CMD_BRK), (op.SLC_AYT, op.CMD_AYT),
    (op.SLC_ABORT, op.CMD_ABORT), (op.SLC_EOF, op.CMD_EOF), (op.SLC_SUSP, op.CMD_SUSP),
)


class State:
    """LINEMODE state. mode: the mode a server asks for as LINEMODE turns on. slc: our
    characters, SLC_COUNT (flags, value) pairs (function 1 first), or None: none of our own.
    A slc of another length is a ValueError."""

    def __init__(self, mode=0, slc=None):
        if slc is not None and len(slc) != op.SLC_COUNT:
            raise ValueError("slc needs SLC_COUNT (flags, value) pairs")
        self.mode = mode
        self.slc = None if slc is None else list(slc)
        self.current = 0
        self.forward = False
        self.forwardmask = bytearray(FORWARDMASK_SIZE)
        self.table = [(0, 0)] * op.SLC_COUNT


def _slc_ok(function, flags):
    return function not in (op.SLC_SYNCH, op.SLC_AO) or \
        (flags & op.SLC_LEVELBITS) == op.SLC_NOSUPPORT


def _cap(lm, function):
    cap = (op.SLC_DEFAULT, 0)
    if not _slc_ok(function, op.SLC_DEFAULT):
        cap = (op.SLC_NOSUPPORT, 0)
    elif lm.slc is not None:
        flags, value = lm.slc[function - 1]
        cap = (flags & _SETTING, value)
    return cap


def _send_mode(t, mode, decoder):
    return t._send_sb(op.OPT_LINEMODE, op.LM_MODE, bytes((mode,)), decoder)


def _send_slc(t, triplets, lm_all, decoder):
    body = bytearray(triplets)
    if lm_all is not None:
        for f in range(1, op.SLC_COUNT + 1):
            flags, value = lm_all.table[f - 1]
            body += bytes((f, flags, value))
    return t._send_sb(op.OPT_LINEMODE, op.LM_SLC, body, decoder)


def _mode_event(t, mode):
    ev = core.Event(core.EV_LINEMODE)
    ev.linemode_what = op.LM_MODE
    ev.linemode_mode = mode
    t._emit(ev)


def _forward_event(t, forward):
    ev = core.Event(core.EV_LINEMODE)
    ev.linemode_what = op.LM_FORWARDMASK
    ev.linemode_forward = forward
    t._emit(ev)


def _open(t, lm):
    """The client's opening: export every function, NOSUPPORT ones included (RFC 1184,
    2.4), or import the server's characters."""
    triplets = bytearray()
    if lm.slc is not None:
        for f in range(1, op.SLC_COUNT + 1):
            flags, value = lm.table[f - 1]
            triplets += bytes((f, flags, value))
    if len(triplets) == 0:
        triplets = bytearray((0, op.SLC_DEFAULT, 0))
    if not t.ended:
        _send_slc(t, triplets, None, True)


def _start(lm, function, local):
    """A function's setting as LINEMODE turns on: the client's own; the server's own when it
    agrees to the client's (DEFAULT), else NOSUPPORT until the client asks or sets it."""
    cap = _cap(lm, function)
    if not local and (cap[0] & op.SLC_LEVELBITS) != op.SLC_DEFAULT:
        cap = (op.SLC_NOSUPPORT, 0)
    return cap


def _on_change(t, state, local, on):
    lm = state
    if on:
        lm.current = 0
        lm.forward = False
        lm.forwardmask = bytearray(FORWARDMASK_SIZE)
        # The server starts what it has a character for at NOSUPPORT (RFC 1184, 3)
        lm.table = [_start(lm, f, local) for f in range(1, op.SLC_COUNT + 1)]
        t._request(op.OPT_LFLOW, local, True, True)
        if local:
            _open(t, lm)
        elif lm.mode != 0:
            _send_mode(t, lm.mode, True)


def _mode_in(t, lm, client, data):
    if len(data) != 2:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_LINEMODE)
    else:
        ack = (data[1] & op.LM_MODE_ACK) != 0
        in_effect = (data[1] | op.LM_MODE_ACK) == (lm.current | op.LM_MODE_ACK)
        mode = data[1] & MODE_KNOWN
        changed = mode != lm.current
        if in_effect or (ack and client):
            pass
        elif ack:
            if changed:
                lm.current = mode
                _mode_event(t, mode)
        else:
            lm.current = mode
            _send_mode(t, mode | op.LM_MODE_ACK, True)
            if changed:
                _mode_event(t, mode)


def _slc_one(lm, client, f, mod, value):
    """Decide one triplet: the answer (f, mod, value), or None."""
    answer = None
    setting = mod & _SETTING
    level = mod & op.SLC_LEVELBITS
    ack = (mod & op.SLC_ACK) != 0
    if f > op.SLC_COUNT:
        if not ack and level != op.SLC_NOSUPPORT:
            answer = (f, op.SLC_NOSUPPORT, 0)
    else:
        now_flags, now_value = lm.table[f - 1]
        any_value = level in (op.SLC_NOSUPPORT, op.SLC_DEFAULT)
        if now_flags == setting and (any_value or now_value == value):
            pass
        elif ack:
            if client:
                lm.table[f - 1] = (setting, value)
        else:
            cap = _cap(lm, f)
            ours = cap[0] & op.SLC_LEVELBITS
            agree = False
            own = False
            if level == op.SLC_NOSUPPORT:
                agree = True
            elif level == op.SLC_DEFAULT:
                own = ours != op.SLC_DEFAULT
            elif ours in (op.SLC_VALUE, op.SLC_DEFAULT):
                agree = True
            elif ours == op.SLC_CANTCHANGE:
                agree = cap[1] == value
                own = not agree and level == op.SLC_VALUE
            if agree:
                lm.table[f - 1] = (setting, value)
                answer = (f, setting | op.SLC_ACK, value)
            elif own:
                lm.table[f - 1] = cap
                answer = (f, cap[0], cap[1])
            else:
                lm.table[f - 1] = (op.SLC_NOSUPPORT, 0)
                answer = (f, op.SLC_NOSUPPORT, 0)
    return answer


def _slc_in(t, lm, client, data):
    if len(data) % 3 != 0:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_LINEMODE)
    else:
        before = list(lm.table)
        answers = bytearray()
        send_all = False
        bad = False
        for i in range(0, len(data), 3):
            f, mod, value = data[i], data[i + 1], data[i + 2]
            level = mod & op.SLC_LEVELBITS
            if f != 0:
                answer = _slc_one(lm, client, f, mod, value)
                if answer is not None:
                    answers += bytes(answer)
            elif client or (mod & op.SLC_ACK) != 0 or level not in (op.SLC_DEFAULT, op.SLC_VALUE):
                bad = True
            else:
                if level == op.SLC_DEFAULT:
                    lm.table = [_cap(lm, n) for n in range(1, op.SLC_COUNT + 1)]
                send_all = True
        if len(answers) > 0 or send_all:
            _send_slc(t, answers, lm if send_all else None, True)
        if bad:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_LINEMODE)
        f = 1
        while f <= op.SLC_COUNT and not t.ended:
            if lm.table[f - 1] != before[f - 1]:
                ev = core.Event(core.EV_LINEMODE)
                ev.linemode_what = op.LM_SLC
                ev.linemode_function = f
                ev.linemode_flags, ev.linemode_value = lm.table[f - 1]
                t._emit(ev)
            f += 1


def _forward_in(t, lm, client, data):
    verb = data[0]
    to_client = verb in (op.CMD_DO, op.CMD_DONT)
    if len(data) < 2 or data[1] != op.LM_FORWARDMASK:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_LINEMODE)
    elif to_client != client:
        t._warn(core.WARN_SB_NOT_ON, op.OPT_LINEMODE)
    elif verb == op.CMD_DO:
        if len(data) - 2 > FORWARDMASK_SIZE:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_LINEMODE)
        else:
            mask = bytearray(FORWARDMASK_SIZE)
            mask[0:len(data) - 2] = data[2:]
            lm.forwardmask = mask
            lm.forward = True
            t._send_sb(op.OPT_LINEMODE, op.CMD_WILL, bytes((op.LM_FORWARDMASK,)), True)
            _forward_event(t, True)
    elif len(data) != 2:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_LINEMODE)
    elif verb == op.CMD_DONT:
        lm.forwardmask = bytearray(FORWARDMASK_SIZE)
        lm.forward = False
        _forward_event(t, False)
    else:
        lm.forward = verb == op.CMD_WILL
        _forward_event(t, lm.forward)


def _on_sb(t, state, data):
    client = t._sb_local(op.OPT_LINEMODE)
    server = False
    what = data[0] if len(data) > 0 else 0
    if not client:
        server = t._sb_remote(op.OPT_LINEMODE)
    if not client and not server:
        t._warn(core.WARN_SB_NOT_ON, op.OPT_LINEMODE)
    elif what == op.LM_MODE:
        _mode_in(t, state, client, data)
    elif what == op.LM_SLC:
        _slc_in(t, state, client, data[1:])
    elif op.CMD_WILL <= what <= op.CMD_DONT:
        _forward_in(t, state, client, data)
    else:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_LINEMODE)


# min_sb: the option byte, SLC and a triplet for each of the 30 functions.
option = core.Option(op.OPT_LINEMODE, 2 + 3 * op.SLC_COUNT, _on_change, _on_sb,
                     core.POLICY_LOCAL | core.POLICY_REMOTE)


def _state(t):
    slot = t._find(op.OPT_LINEMODE)
    return slot.state if slot is not None else None


def _on(t):
    return t.local_enabled(op.OPT_LINEMODE) or t.remote_enabled(op.OPT_LINEMODE)


def set_mode(t, mode):
    """Ask for a mode: the server asks the client; the client asks the server, and switches
    at once."""
    rc = core.ERR
    lm = _state(t)
    if lm is not None and not t.ended and (mode & MODE_KNOWN) == mode:
        rc = core.OK
        if t.local_enabled(op.OPT_LINEMODE):
            rc = _send_mode(t, mode, False)
            if rc == core.OK:
                lm.current = mode
        else:
            lm.mode = mode
            if t.remote_enabled(op.OPT_LINEMODE) and mode != lm.current:
                rc = _send_mode(t, mode, False)
    return rc


def mode(t):
    """The mode in effect (0 while LINEMODE is off)."""
    lm = _state(t)
    return lm.current if lm is not None and _on(t) else 0


def set_slc(t, function, flags, value):
    """Set one of our special characters and tell the peer, while LINEMODE is on."""
    rc = core.ERR
    lm = _state(t)
    if lm is not None and not t.ended and 1 <= function <= op.SLC_COUNT and \
            (flags & _SETTING) == flags and 0 <= value <= 0xFF and _slc_ok(function, flags) and \
            _on(t):
        rc = _send_slc(t, bytes((function, flags, value)), None, False)
        if rc == core.OK:
            lm.table[function - 1] = (flags, value)
    return rc


def get_slc(t, function):
    """A special character in effect: (flags, value), or None."""
    lm = _state(t)
    entry = None
    if lm is not None and 1 <= function <= op.SLC_COUNT and _on(t):
        entry = lm.table[function - 1]
    return entry


def import_slc(t, defaults):
    """Client: ask for the server's characters, its defaults or those in effect."""
    rc = core.ERR
    if _state(t) is not None and not t.ended and t.local_enabled(op.OPT_LINEMODE):
        level = op.SLC_DEFAULT if defaults else op.SLC_VALUE
        rc = _send_slc(t, bytes((0, level, 0)), None, False)
    return rc


def forwardmask(t, mask):
    """Server: send a forward mask (1..32 bytes), or stop the client using one (empty)."""
    rc = core.ERR
    lm = _state(t)
    if lm is not None and not t.ended and t.remote_enabled(op.OPT_LINEMODE) and \
            len(mask) <= FORWARDMASK_SIZE:
        if len(mask) > 0:
            rc = t._send_sb(op.OPT_LINEMODE, op.CMD_DO, bytes((op.LM_FORWARDMASK,)) + bytes(mask),
                            False)
        else:
            rc = t._send_sb(op.OPT_LINEMODE, op.CMD_DONT, bytes((op.LM_FORWARDMASK,)), False)
            if rc == core.OK:
                lm.forward = False
    return rc


def forwards(t, ch):
    """Client: whether ch (0..255) should send the buffered input now."""
    forward = False
    lm = _state(t)
    if lm is not None and 0 <= ch <= 0xFF and t.local_enabled(op.OPT_LINEMODE):
        if lm.forward and (ch < 128 or t.bin_tx):
            forward = (lm.forwardmask[ch // 8] & (0x80 >> (ch % 8))) != 0
        for f in (op.SLC_FORW1, op.SLC_FORW2):
            flags, value = lm.table[f - 1]
            level = flags & op.SLC_LEVELBITS
            forward = forward or (level in (op.SLC_VALUE, op.SLC_CANTCHANGE) and value == ch)
    return forward


def trap(t, key):
    """Client with TRAPSIG: (command, flags) for a trapped key, or (0, 0)."""
    found = (0, 0)
    lm = _state(t)
    if lm is not None and t.local_enabled(op.OPT_LINEMODE) and \
            (lm.current & op.LM_MODE_TRAPSIG) != 0:
        for function, command in _TRAPS:
            flags, value = lm.table[function - 1]
            level = flags & op.SLC_LEVELBITS
            if found[0] == 0 and level in (op.SLC_VALUE, op.SLC_CANTCHANGE) and value == key:
                found = (command, flags)
    return found
