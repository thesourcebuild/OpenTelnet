"""
The COM-PORT-OPTION (RFC 2217). The twin of src/otelnet_opt_comport.c: the client registers
it with POLICY_LOCAL, the access server with POLICY_REMOTE and a State. BINARY is requested
both ways as soon as COM-PORT turns on.

- The access server gets each of the client's commands as an EV_COMPORT event, applies it,
  and answers with confirm(). Value 0 of the SET commands, and SET-CONTROL's request values,
  ask for the current setting (comport_query); a value out of RFC 2217's range is a query of
  value 0 with WARN_SB_MALFORMED; PURGE-DATA outside 1..3 is dropped. notify() reports line
  and modem state through the client's masks.
- The client sends commands with send(); each answer and notification is an EV_COMPORT
  event with the client's command code.
- Both: flow() suspends or resumes the peer; signature() sends ours or asks for the peer's.
"""

from otelnet import core
from otelnet import opcodes as op

_LAST = op.CPC_PURGE_DATA


class State:
    """COM-PORT state of an access server: the client's masks, as confirmed."""

    def __init__(self):
        self.linestate_mask = 0
        self.modemstate_mask = 0xFF


def _width(command):
    """The size of a command's value: 4, 1, 0, or -1 (none sent with a value)."""
    width = -1
    if command == op.CPC_SET_BAUDRATE:
        width = 4
    elif command in (op.CPC_SET_DATASIZE, op.CPC_SET_PARITY, op.CPC_SET_STOPSIZE,
                     op.CPC_SET_CONTROL, op.CPC_SET_LINESTATE_MASK,
                     op.CPC_SET_MODEMSTATE_MASK, op.CPC_PURGE_DATA):
        width = 1
    elif command in (op.CPC_FLOWCONTROL_SUSPEND, op.CPC_FLOWCONTROL_RESUME):
        width = 0
    return width


def _event(t, command, value, query, text=b""):
    ev = core.Event(core.EV_COMPORT)
    ev.comport_command = command
    ev.comport_value = value
    ev.comport_query = query
    ev.comport_text = bytes(text)
    t._emit(ev)


def _setting(command, value):
    """(ok, query) for a SET-DATASIZE, -PARITY, -STOPSIZE or SET-CONTROL value."""
    query = value == op.CPC_REQUEST
    if command == op.CPC_SET_DATASIZE:
        ok = query or 5 <= value <= 8
    elif command == op.CPC_SET_PARITY:
        ok = query or op.CPC_PARITY_NONE <= value <= op.CPC_PARITY_SPACE
    elif command == op.CPC_SET_STOPSIZE:
        ok = query or op.CPC_STOPSIZE_1 <= value <= op.CPC_STOPSIZE_1_5
    elif command == op.CPC_SET_CONTROL:
        query = value in (op.CPC_CONTROL_FLOW_REQUEST, op.CPC_CONTROL_BREAK_REQUEST,
                          op.CPC_CONTROL_DTR_REQUEST, op.CPC_CONTROL_RTS_REQUEST,
                          op.CPC_CONTROL_INFLOW_REQUEST)
        ok = value <= op.CPC_CONTROL_FLOW_DSR
    else:
        query = False
        ok = True
    return ok, query


def _value(data):
    v = 0
    for b in data:
        v = (v << 8) | b
    return v


def _command(t, command, data):
    width = _width(command)
    if command == op.CPC_SIGNATURE:
        _event(t, command, 0, len(data) == 0, data)
    elif command in (op.CPC_NOTIFY_LINESTATE, op.CPC_NOTIFY_MODEMSTATE):
        t._warn(core.WARN_SB_NOT_ON, op.OPT_COM_PORT)
    elif width != len(data):
        t._warn(core.WARN_SB_MALFORMED, op.OPT_COM_PORT)
    elif width == 4:
        baud = _value(data)
        _event(t, command, baud, baud == 0)
    elif width == 0:
        _event(t, command, 0, False)
    elif command == op.CPC_PURGE_DATA:
        if op.CPC_PURGE_RX <= data[0] <= op.CPC_PURGE_BOTH:
            _event(t, command, data[0], False)
        else:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_COM_PORT)
    else:
        ok, query = _setting(command, data[0])
        if ok:
            _event(t, command, data[0], query)
        else:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_COM_PORT)
            _event(t, command, 0, True)


def _answer(t, command, data):
    width = _width(command)
    if command in (op.CPC_NOTIFY_LINESTATE, op.CPC_NOTIFY_MODEMSTATE):
        width = 1
    if command == op.CPC_SIGNATURE:
        _event(t, command, 0, len(data) == 0, data)
    elif width != len(data):
        t._warn(core.WARN_SB_MALFORMED, op.OPT_COM_PORT)
    else:
        _event(t, command, _value(data), False)


def _on_change(t, state, local, on):
    if not local and on:
        state.linestate_mask = 0
        state.modemstate_mask = 0xFF
    if on:
        t._request(op.OPT_BINARY, True, True, True)
        t._request(op.OPT_BINARY, False, True, True)


def _on_sb(t, state, data):
    code = data[0] if len(data) > 0 else 0xFF
    if code <= _LAST:
        if t.remote_enabled(op.OPT_COM_PORT):
            _command(t, code, bytes(data[1:]))
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_COM_PORT)
    elif op.CPC_SERVER_OFFSET <= code <= op.CPC_SERVER_OFFSET + _LAST:
        if t.local_enabled(op.OPT_COM_PORT):
            _answer(t, code - op.CPC_SERVER_OFFSET, bytes(data[1:]))
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_COM_PORT)
    else:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_COM_PORT)


# min_sb: the option byte, SET-BAUDRATE and its 4 bytes.
option = core.Option(op.OPT_COM_PORT, 6, _on_change, _on_sb, core.POLICY_REMOTE)


def _put(t, code, value, width):
    body = bytes((value >> (8 * (width - 1 - i))) & 0xFF for i in range(width))
    return t._send_sb(op.OPT_COM_PORT, code, body, False)


def _side(t):
    """0 (the client), 100 (the access server), or -1 while COM-PORT is off."""
    side = -1
    if not t.ended:
        if t.local_enabled(op.OPT_COM_PORT):
            side = 0
        elif t.remote_enabled(op.OPT_COM_PORT):
            side = op.CPC_SERVER_OFFSET
    return side


def send(t, command, value):
    """Client: send a command, while our COM-PORT is on."""
    rc = core.ERR
    width = _width(command)
    if not t.ended and t.local_enabled(op.OPT_COM_PORT) and \
            (width == 4 and 0 <= value <= 0xFFFFFFFF or width == 1 and 0 <= value <= 0xFF):
        rc = _put(t, command, value, width)
    return rc


def confirm(t, command, value):
    """Access server: answer a client's command with the setting now in use."""
    rc = core.ERR
    width = _width(command)
    slot = t._find(op.OPT_COM_PORT)
    if slot is not None and not t.ended and t.remote_enabled(op.OPT_COM_PORT) and \
            (width == 4 and 0 <= value <= 0xFFFFFFFF or width == 1 and 0 <= value <= 0xFF):
        rc = _put(t, command + op.CPC_SERVER_OFFSET, value, width)
        if rc == core.OK and command == op.CPC_SET_LINESTATE_MASK:
            slot.state.linestate_mask = value
        elif rc == core.OK and command == op.CPC_SET_MODEMSTATE_MASK:
            slot.state.modemstate_mask = value
    return rc


def notify(t, command, state):
    """Access server: report a line or modem state, through the client's mask."""
    rc = core.ERR
    slot = t._find(op.OPT_COM_PORT)
    if slot is not None and not t.ended and t.remote_enabled(op.OPT_COM_PORT) and \
            command in (op.CPC_NOTIFY_LINESTATE, op.CPC_NOTIFY_MODEMSTATE):
        mask = slot.state.linestate_mask if command == op.CPC_NOTIFY_LINESTATE \
            else slot.state.modemstate_mask
        shown = state & mask & 0xFF
        rc = core.OK
        if shown != 0:
            rc = _put(t, command + op.CPC_SERVER_OFFSET, shown, 1)
    return rc


def flow(t, suspend):
    """Ask the peer to suspend (True) or resume (False) sending."""
    rc = core.ERR
    side = _side(t)
    if side >= 0:
        code = op.CPC_FLOWCONTROL_SUSPEND if suspend else op.CPC_FLOWCONTROL_RESUME
        rc = _put(t, code + side, 0, 0)
    return rc


def signature(t, text=b""):
    """Send our signature, or with no text ask for the peer's."""
    rc = core.ERR
    side = _side(t)
    if side >= 0:
        rc = t._send_sb(op.OPT_COM_PORT, op.CPC_SIGNATURE + side, text, False)
    return rc
