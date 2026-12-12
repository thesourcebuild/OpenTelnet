"""
The NAWS option: Negotiate About Window Size (RFC 1073). The twin of src/otelnet_opt_naws.c.

- The peer's side (a server): each report while the peer's NAWS is on is an EV_WINDOW
  event. A payload of 4 or more bytes uses its first 4; a shorter one is malformed.
- Our side (a client): set_window() keeps the size, and it is sent as soon as our NAWS turns
  on, then on each change.
"""

from otelnet import core
from otelnet import opcodes as op


class State:
    """NAWS state: the size our side reports."""

    def __init__(self):
        self.width = 0
        self.height = 0
        self.have_size = False


def _send(t, naws, decoder):
    size = bytes(((naws.width >> 8) & 0xFF, naws.width & 0xFF,
                  (naws.height >> 8) & 0xFF, naws.height & 0xFF))
    msg = bytearray((op.CMD_IAC, op.CMD_SB, op.OPT_NAWS))
    core._put_escaped(msg, size)
    msg.append(op.CMD_IAC)
    msg.append(op.CMD_SE)
    return t._send_message(msg, decoder)


def _on_change(t, state, local, on):
    if local and on and state is not None and state.have_size:
        _send(t, state, True)


def _on_sb(t, state, data):
    if not t.remote_enabled(op.OPT_NAWS):
        t._warn(core.WARN_SB_NOT_ON, op.OPT_NAWS)
    elif len(data) < 4:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_NAWS)
    else:
        ev = core.Event(core.EV_WINDOW)
        ev.window_width = (data[0] << 8) | data[1]
        ev.window_height = (data[2] << 8) | data[3]
        t._emit(ev)


# min_sb: the option byte and the 4 size bytes.
option = core.Option(op.OPT_NAWS, 5, _on_change, _on_sb, core.POLICY_LOCAL)


def set_window(t, width, height):
    """Set the window size our side reports, and send it now if our NAWS is on."""
    rc = core.ERR
    slot = t._find(op.OPT_NAWS)
    if slot is not None and slot.state is not None and not t.ended:
        naws = slot.state
        naws.width = width & 0xFFFF
        naws.height = height & 0xFFFF
        naws.have_size = True
        rc = core.OK
        if t.local_enabled(op.OPT_NAWS):
            rc = _send(t, naws, False)
    return rc
