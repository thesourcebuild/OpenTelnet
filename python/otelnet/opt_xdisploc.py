"""
The X-DISPLAY-LOCATION option (RFC 1096). The twin of src/otelnet_opt_xdisploc.c.

- The peer's side (the sender of DO): as soon as the peer's XDISPLOC turns on, SEND goes out;
  each IS is an EV_XDISPLOC event with the display. An IS with no text is
  WARN_SB_MALFORMED. request() asks again.
- Our side: each SEND is answered with IS and State.display.
"""

from otelnet import core
from otelnet import opcodes as op


class State:
    """XDISPLOC state: our X display (bytes), "<host>:<dispnum>[.<screennum>]"."""

    def __init__(self, display=b""):
        self.display = display


def _on_change(t, state, local, on):
    if not local and on:
        t._send_sb(op.OPT_XDISPLOC, op.SB_SEND, b"", True)


def _on_sb(t, state, data):
    if len(data) == 1 and data[0] == op.SB_SEND:
        if t.local_enabled(op.OPT_XDISPLOC):
            t._send_sb(op.OPT_XDISPLOC, op.SB_IS, state.display or b"", True)
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_XDISPLOC)
    elif len(data) >= 2 and data[0] == op.SB_IS:
        if t.remote_enabled(op.OPT_XDISPLOC):
            t._text_event(core.EV_XDISPLOC, data[1:])
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_XDISPLOC)
    else:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_XDISPLOC)


# min_sb: the display's length has no limit; 32 is a working minimum.
option = core.Option(op.OPT_XDISPLOC, 32, _on_change, _on_sb, core.POLICY_LOCAL)


def request(t):
    """Ask the peer for its X display location."""
    rc = core.ERR
    if not t.ended and t.remote_enabled(op.OPT_XDISPLOC):
        rc = t._send_sb(op.OPT_XDISPLOC, op.SB_SEND, b"", False)
    return rc
