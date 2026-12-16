"""
MSSP, the MUD Server Status Protocol (option 70): a MUD server's status, for the crawlers of
MUD listings. The MUD community's option, not in the IANA registry. The twin of
src/otelnet_opt_mssp.c.

- Our side (a server): registered with POLICY_LOCAL and a State, and offered
  (request_local()). When the peer agrees (DO), the table goes out at once in one
  subnegotiation: MSSP_VAR name MSSP_VAL value ... Consecutive entries with the same name are
  one variable with several values (an MSSP array). The table is read when it is sent. An
  empty table sends nothing.
- The peer's side (a crawler): registered with POLICY_REMOTE, so the server's WILL is
  answered with DO. Its table comes as one EV_MSSP per value (mssp_name, mssp_value,
  mssp_index, mssp_count), the name repeated for each value of an array. A name with no value
  of its own is skipped. A block that doesn't start with MSSP_VAR, has an empty name, or holds
  no value at all is WARN_SB_MALFORMED.
"""

from otelnet import core
from otelnet import opcodes as op


class State:
    """MSSP state of a server: the table, a list of (name, value) bytes pairs. Neither holds
    the bytes MSSP_VAR or MSSP_VAL (1, 2); names are not empty."""

    def __init__(self, vars=()):
        self.vars = list(vars)


def _token_end(data, start):
    """Where the token starting at start ends: the next MSSP_VAR or MSSP_VAL, or the end."""
    i = start
    while i < len(data) and data[i] != op.MSSP_VAR and data[i] != op.MSSP_VAL:
        i += 1
    return i


def _count(data):
    """The number of values of a valid table, or -1."""
    ok = len(data) > 0 and data[0] == op.MSSP_VAR
    values = 0
    r = 0
    while ok and r < len(data):
        end = _token_end(data, r + 1)
        if data[r] == op.MSSP_VAR:
            ok = end > r + 1
        else:
            values += 1
        r = end
    return values if ok and 0 < values <= 0xFFFF else -1


def _send_table(t, state):
    if state is not None and len(state.vars) > 0:
        msg = bytearray((op.CMD_IAC, op.CMD_SB, op.OPT_MSSP))
        previous = None
        for name, value in state.vars:
            if previous is None or name != previous:
                msg.append(op.MSSP_VAR)
                core._put_escaped(msg, name)
                previous = name
            msg.append(op.MSSP_VAL)
            core._put_escaped(msg, value)
        msg.append(op.CMD_IAC)
        msg.append(op.CMD_SE)
        t._send_message(msg, True)


def _on_change(t, state, local, on):
    if local and on:
        _send_table(t, state)


def _on_sb(t, state, data):
    if not t._sb_remote(op.OPT_MSSP):
        t._warn(core.WARN_SB_NOT_ON, op.OPT_MSSP)
    else:
        count = _count(data)
        if count < 0:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_MSSP)
        else:
            name = b""
            index = 0
            r = 0
            while r < len(data) and not t.ended:
                end = _token_end(data, r + 1)
                if data[r] == op.MSSP_VAR:
                    name = bytes(data[r + 1:end])
                else:
                    ev = core.Event(core.EV_MSSP)
                    ev.mssp_name = name
                    ev.mssp_value = bytes(data[r + 1:end])
                    ev.mssp_index = index
                    ev.mssp_count = count
                    t._emit(ev)
                    index += 1
                r = end


# min_sb: a table has no limit; 32 is a working minimum.
option = core.Option(op.OPT_MSSP, 32, _on_change, _on_sb, core.POLICY_LOCAL)
