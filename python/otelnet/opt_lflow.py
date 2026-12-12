"""
The TOGGLE-FLOW-CONTROL option (RFC 1372). The twin of src/otelnet_opt_lflow.c.

- The peer's side (a server, the sender of DO): as soon as the peer's LFLOW turns on,
  RESTART-ANY or RESTART-XON goes out (RESTART-ANY unless set_restart() chose RESTART-XON).
  send() sends OFF, ON, RESTART-ANY or RESTART-XON at any time.
- Our side (a client): flow control is on as soon as our LFLOW turns on, which an EV_LFLOW
  event with mode ON says; each command received is an EV_LFLOW event.
"""

from otelnet import core
from otelnet import opcodes as op


class State:
    """LFLOW state (optional: without it, RESTART-ANY)."""

    def __init__(self, restart=op.LFLOW_RESTART_ANY):
        self.restart = restart


def _event(t, mode):
    ev = core.Event(core.EV_LFLOW)
    ev.lflow_mode = mode
    t._emit(ev)


def _on_change(t, state, local, on):
    if not local and on:
        mode = op.LFLOW_RESTART_ANY
        if state is not None and state.restart == op.LFLOW_RESTART_XON:
            mode = op.LFLOW_RESTART_XON
        t._send_sb(op.OPT_LFLOW, mode, b"", True)
    elif local and on:
        _event(t, op.LFLOW_ON)


def _on_sb(t, state, data):
    if not t.local_enabled(op.OPT_LFLOW):
        t._warn(core.WARN_SB_NOT_ON, op.OPT_LFLOW)
    elif len(data) != 1 or data[0] > op.LFLOW_RESTART_XON:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_LFLOW)
    else:
        _event(t, data[0])


# min_sb: the option byte and a command.
option = core.Option(op.OPT_LFLOW, 2, _on_change, _on_sb, 0)


def send(t, mode):
    """Send a flow control command, while the peer's LFLOW is on."""
    rc = core.ERR
    if not t.ended and 0 <= mode <= op.LFLOW_RESTART_XON and t.remote_enabled(op.OPT_LFLOW):
        rc = t._send_sb(op.OPT_LFLOW, mode, b"", False)
    return rc


def set_restart(t, mode):
    """Choose the restart rule sent when the peer's LFLOW turns on."""
    rc = core.ERR
    slot = t._find(op.OPT_LFLOW)
    if slot is not None and slot.state is not None and \
            mode in (op.LFLOW_RESTART_ANY, op.LFLOW_RESTART_XON):
        slot.state.restart = mode
        rc = core.OK
    return rc
