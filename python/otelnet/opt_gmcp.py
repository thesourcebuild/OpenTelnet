"""
GMCP, the Generic MUD Communication Protocol (option 201): messages "Package.Message <data>"
both ways, beside the data stream, the data JSON. The MUD community's option, not in the IANA
registry. The twin of src/otelnet_opt_gmcp.c.

The server offers it (registered with POLICY_LOCAL, then request_local()) and the client
agrees (registered with POLICY_REMOTE). Once it is on, on either side, both send: send(), and
each message received is an EV_GMCP event with its package and message (gmcp_package,
"Core.Hello") and the data after the space (gmcp_data, maybe empty). The JSON isn't read. A
block that is empty, or starts with a space, is WARN_SB_MALFORMED.
"""

from otelnet import core
from otelnet import opcodes as op

_SPACE = 0x20


def _on_sb(t, state, data):
    if not t._sb_local(op.OPT_GMCP) and not t._sb_remote(op.OPT_GMCP):
        t._warn(core.WARN_SB_NOT_ON, op.OPT_GMCP)
    elif len(data) == 0 or data[0] == _SPACE:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_GMCP)
    else:
        raw = bytes(data)
        space = raw.find(b" ")
        ev = core.Event(core.EV_GMCP)
        ev.gmcp_package = raw if space < 0 else raw[:space]
        ev.gmcp_data = b"" if space < 0 else raw[space + 1:]
        t._emit(ev)


# min_sb: a message has no limit; 32 is a working minimum.
option = core.Option(op.OPT_GMCP, 32, None, _on_sb, 0)


def send(t, package, data=b""):
    """Send a message: the package and message (bytes, "Core.Hello": not empty, no space),
    then a space and data (JSON, sent as it is) when there is data. ERR unless GMCP is on, on
    either side, for a package that is empty or holds a space, or when the send failed."""
    rc = core.ERR
    if not t.ended and len(package) > 0 and b" " not in package and \
            (t.local_enabled(op.OPT_GMCP) or t.remote_enabled(op.OPT_GMCP)):
        msg = bytearray((op.CMD_IAC, op.CMD_SB, op.OPT_GMCP))
        core._put_escaped(msg, package)
        if len(data) > 0:
            msg.append(_SPACE)
            core._put_escaped(msg, data)
        msg.append(op.CMD_IAC)
        msg.append(op.CMD_SE)
        rc = t._send_message(msg, False)
    return rc
