"""
ZMP, the Zenith MUD Protocol (option 93): commands with arguments both ways, beside the data
stream. The MUD community's option, not in the IANA registry. The twin of
src/otelnet_opt_zmp.c.

The server offers it (registered with POLICY_LOCAL, then request_local()) and the client
agrees (registered with POLICY_REMOTE). Once it is on, on either side, both send: send(), and
each command received is an EV_ZMP event: zmp_argc strings, the command first, each ending in
NUL in zmp_data, where arg() finds one. A block that doesn't end in NUL, or whose command is
empty, is WARN_SB_MALFORMED. ZMP's own zmp package (zmp.ping, zmp.check, zmp.ident) is the
application's to answer.
"""

from otelnet import core
from otelnet import opcodes as op


def _on_sb(t, state, data):
    if not t._sb_local(op.OPT_ZMP) and not t._sb_remote(op.OPT_ZMP):
        t._warn(core.WARN_SB_NOT_ON, op.OPT_ZMP)
    elif len(data) == 0 or data[0] == 0 or data[len(data) - 1] != 0:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_ZMP)
    else:
        raw = bytes(data)
        argc = raw.count(b"\x00")
        if argc > 0xFFFF:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_ZMP)
        else:
            ev = core.Event(core.EV_ZMP)
            ev.zmp_data = raw
            ev.zmp_argc = argc
            t._emit(ev)


# min_sb: a command has no limit; 16 is a working minimum.
option = core.Option(op.OPT_ZMP, 16, None, _on_sb, 0)


def send(t, args):
    """Send a command: args, a list of bytes, the command first (not empty), then its
    arguments, which may be; none holds a NUL. ERR unless ZMP is on, on either side, for no
    command or an empty one, a string holding NUL, or when the send failed."""
    rc = core.ERR
    ok = not t.ended and len(args) > 0 and len(args[0]) > 0
    for a in args:
        ok = ok and b"\x00" not in a
    if ok and (t.local_enabled(op.OPT_ZMP) or t.remote_enabled(op.OPT_ZMP)):
        msg = bytearray((op.CMD_IAC, op.CMD_SB, op.OPT_ZMP))
        for a in args:
            core._put_escaped(msg, a)
            msg.append(0)
        msg.append(op.CMD_IAC)
        msg.append(op.CMD_SE)
        rc = t._send_message(msg, False)
    return rc


def arg(ev, index):
    """One string of an EV_ZMP event, without its NUL: the command (index 0) or an argument;
    None when ev isn't a ZMP event or index is past its zmp_argc (otelnet_zmp_arg())."""
    found = None
    if ev.type == core.EV_ZMP and 0 <= index < ev.zmp_argc:
        found = ev.zmp_data.split(b"\x00")[index]
    return found
