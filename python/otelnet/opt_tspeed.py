"""
The TERMINAL-SPEED option (RFC 1079). The twin of src/otelnet_opt_tspeed.c.

- The peer's side (the sender of DO): as soon as the peer's TSPEED turns on, SEND goes out;
  each IS is an EV_TSPEED event. The IS must be "tx,rx": decimal digits with no leading
  zeros, each at most 4294967295; anything else is WARN_SB_MALFORMED. request() asks again.
- Our side: each SEND is answered with IS "tx,rx" from State.
"""

from otelnet import core
from otelnet import opcodes as op

_COMMA = 0x2C
_ZERO = 0x30
_NINE = 0x39


class State:
    """TSPEED state: our speeds, in bits per second."""

    def __init__(self, tx=0, rx=0):
        self.tx = tx
        self.rx = rx


def _number(text):
    """One speed: 1 or more digits, no leading zero, at most 4294967295; or -1."""
    ok = 0 < len(text) <= 10 and (len(text) == 1 or text[0] != _ZERO)
    value = 0
    for b in text:
        ok = ok and _ZERO <= b <= _NINE
        if ok:
            value = value * 10 + (b - _ZERO)
    return value if ok and value <= 0xFFFFFFFF else -1


def _on_change(t, state, local, on):
    if not local and on:
        t._send_sb(op.OPT_TSPEED, op.SB_SEND, b"", True)


def _on_sb(t, state, data):
    if len(data) == 1 and data[0] == op.SB_SEND:
        if t.local_enabled(op.OPT_TSPEED):
            text = ("%d,%d" % (state.tx & 0xFFFFFFFF, state.rx & 0xFFFFFFFF)).encode()
            t._send_sb(op.OPT_TSPEED, op.SB_IS, text, True)
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_TSPEED)
    elif len(data) >= 1 and data[0] == op.SB_IS:
        text = bytes(data[1:])
        comma = text.find(b",")
        tx = _number(text[:comma]) if comma >= 0 else -1
        rx = _number(text[comma + 1:]) if comma >= 0 else -1
        if not t.remote_enabled(op.OPT_TSPEED):
            t._warn(core.WARN_SB_NOT_ON, op.OPT_TSPEED)
        elif tx < 0 or rx < 0:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_TSPEED)
        else:
            ev = core.Event(core.EV_TSPEED)
            ev.tspeed_tx = tx
            ev.tspeed_rx = rx
            t._emit(ev)
    else:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_TSPEED)


# min_sb: the option byte, IS and "4294967295,4294967295".
option = core.Option(op.OPT_TSPEED, 23, _on_change, _on_sb, core.POLICY_LOCAL)


def request(t):
    """Ask the peer for its terminal speed."""
    rc = core.ERR
    if not t.ended and t.remote_enabled(op.OPT_TSPEED):
        rc = t._send_sb(op.OPT_TSPEED, op.SB_SEND, b"", False)
    return rc
