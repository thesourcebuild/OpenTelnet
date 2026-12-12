"""
The STATUS option (RFC 859). The twin of src/otelnet_opt_status.c.

- Our side on: a SEND is answered with IS (WILL x for each option on on our side, DO x for
  each on on the peer's; SE as an option code doubled); one IS per decoding call.
- The peer's side on: request() sends SEND; every IS received gives one EV_STATUS per entry,
  numbered by status_index and status_count, after the whole block has been checked; an
  empty IS gives one event with status_count 0. An SB entry's doubled SEs are undone.
"""

from otelnet import core
from otelnet import opcodes as op


def _put_code(msg, code):
    core._put_escaped(msg, bytes((code,)))
    if code == op.CMD_SE:
        msg.append(code)


def _send_is(t):
    msg = bytearray((op.CMD_IAC, op.CMD_SB, op.OPT_STATUS, op.SB_IS))
    for slot in t._slots:
        if (slot.us & core.Q_STATE) == core.Q_YES:
            msg.append(op.CMD_WILL)
            _put_code(msg, slot.option.code)
        if (slot.him & core.Q_STATE) == core.Q_YES:
            msg.append(op.CMD_DO)
            _put_code(msg, slot.option.code)
    msg.append(op.CMD_IAC)
    msg.append(op.CMD_SE)
    t._send_message(msg, True)


def _code(data, i):
    """The option code at i, SE doubling undone: (ok, code, next i)."""
    ok = i < len(data)
    code = 0
    if ok:
        code = data[i]
        if code == op.CMD_SE:
            ok = i + 1 < len(data) and data[i + 1] == op.CMD_SE
            i += 2
        else:
            i += 1
    return ok, code, i


def _valid(data):
    """Check a whole IS (after the IS byte): (ok, the number of entries)."""
    ok = True
    i = 0
    count = 0
    while ok and i < len(data):
        verb = data[i]
        i += 1
        ok = count < 0xFFFF
        count += 1
        if not ok:
            pass
        elif verb in (op.CMD_WILL, op.CMD_DO):
            ok, _, i = _code(data, i)
        elif verb == op.CMD_SB:
            found = False
            ok, _, i = _code(data, i)
            while ok and not found and i < len(data):
                if data[i] != op.CMD_SE:
                    i += 1
                elif i + 1 < len(data) and data[i + 1] == op.CMD_SE:
                    i += 2
                else:
                    found = True
                    i += 1
            ok = ok and found
        else:
            ok = False
    return ok, count


def _entries(t, data, count):
    i = 0
    index = 0
    if count == 0:
        t._emit(core.Event(core.EV_STATUS))
    while i < len(data) and not t.ended:
        verb = data[i]
        i += 1
        ev = core.Event(core.EV_STATUS)
        ev.status_verb = verb
        ev.status_index = index
        ev.status_count = count
        index += 1
        _, ev.status_option, i = _code(data, i)
        if verb == op.CMD_SB:
            params = bytearray()
            found = False
            while not found and i < len(data):
                if data[i] != op.CMD_SE:
                    params.append(data[i])
                    i += 1
                elif i + 1 < len(data) and data[i + 1] == op.CMD_SE:
                    params.append(op.CMD_SE)
                    i += 2
                else:
                    found = True
                    i += 1
            ev.status_sb = bytes(params)
        t._emit(ev)


def _on_sb(t, state, data):
    if len(data) == 1 and data[0] == op.SB_SEND:
        if not t.local_enabled(op.OPT_STATUS):
            t._warn(core.WARN_SB_NOT_ON, op.OPT_STATUS)
        elif t._status_due():
            _send_is(t)
    elif len(data) >= 1 and data[0] == op.SB_IS:
        ok, count = _valid(data[1:])
        if not t.remote_enabled(op.OPT_STATUS):
            t._warn(core.WARN_SB_NOT_ON, op.OPT_STATUS)
        elif not ok:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_STATUS)
        else:
            _entries(t, data[1:], count)
    else:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_STATUS)


# min_sb: the option byte and SEND.
option = core.Option(op.OPT_STATUS, 2, None, _on_sb)


def request(t):
    """Ask the peer for its status (IAC SB STATUS SEND IAC SE)."""
    rc = core.ERR
    if not t.ended and t.remote_enabled(op.OPT_STATUS):
        rc = t._send_message(bytes((op.CMD_IAC, op.CMD_SB, op.OPT_STATUS, op.SB_SEND,
                                    op.CMD_IAC, op.CMD_SE)), False)
    return rc
