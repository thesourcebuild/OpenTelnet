"""
The TERMINAL-TYPE option (RFC 1091). The twin of src/otelnet_opt_ttype.c.

- The peer's side (a server, the sender of DO): as soon as the peer's TTYPE turns on, SEND
  goes out; each IS is an EV_TTYPE event with the name. request() asks for the next name;
  the peer has given all its names when the same one comes twice in a row.
- Our side (a client): each SEND is answered with the next name of State.names, in order; at
  its end the last name goes once more, and the next SEND starts again from the top. The list
  starts from the top each time our TTYPE turns on. An empty list answers "UNKNOWN".
"""

from otelnet import core
from otelnet import opcodes as op

_UNKNOWN = b"UNKNOWN"


class State:
    """TTYPE state: our terminal types (bytes), most specific first."""

    def __init__(self, names=()):
        self.names = list(names)
        self.next = 0


def _on_change(t, state, local, on):
    if local and on:
        state.next = 0
    elif not local and on:
        t._send_sb(op.OPT_TTYPE, op.SB_SEND, b"", True)


def _send_is(t, ttype):
    name = _UNKNOWN
    count = len(ttype.names)
    if count > 0:
        i = count - 1
        if ttype.next < count:
            i = ttype.next
            ttype.next += 1
        else:
            ttype.next = 0
        name = ttype.names[i]
    t._send_sb(op.OPT_TTYPE, op.SB_IS, name, True)


def _on_sb(t, state, data):
    if len(data) == 1 and data[0] == op.SB_SEND:
        if t.local_enabled(op.OPT_TTYPE):
            _send_is(t, state)
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_TTYPE)
    elif len(data) >= 2 and data[0] == op.SB_IS:
        if t.remote_enabled(op.OPT_TTYPE):
            t._text_event(core.EV_TTYPE, data[1:])
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_TTYPE)
    else:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_TTYPE)


# min_sb: the option byte, IS and RFC 1091's longest name (40).
option = core.Option(op.OPT_TTYPE, 42, _on_change, _on_sb, core.POLICY_LOCAL)


def request(t):
    """Ask the peer for its (next) terminal type."""
    rc = core.ERR
    if not t.ended and t.remote_enabled(op.OPT_TTYPE):
        rc = t._send_sb(op.OPT_TTYPE, op.SB_SEND, b"", False)
    return rc
