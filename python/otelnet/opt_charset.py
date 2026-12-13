"""
The CHARSET option (RFC 2066), without translation tables. The twin of
src/otelnet_opt_charset.c.

- A REQUEST from the peer (its side on) is answered with ACCEPTED and the first of its
  character sets that State.names lists (case does not matter), which is then an EV_CHARSET
  event, or with REJECTED. Its offer of a translation table is passed over.
- Our REQUEST (request(), while our side is on) lists State.names, separated by ';'. The
  peer's ACCEPTED is an EV_CHARSET event with the set; its REJECTED, or a translation table
  (answered TTABLE-REJECTED), is one with no text.
- Requests that cross: the server rejects the client's, and the client answers the server's.
"""

from otelnet import core
from otelnet import opcodes as op

_SEP = 0x3B
_TTABLE = b"[TTABLE"


class State:
    """CHARSET state: the character sets we can use (bytes), most preferred first."""

    def __init__(self, names=()):
        self.names = list(names)
        self.requested = False


def _lower(text):
    return bytes(b + 32 if 0x41 <= b <= 0x5A else b for b in text)


def _ours(cs, name):
    low = _lower(name)
    found = False
    for set_name in cs.names:
        found = found or _lower(set_name) == low
    return found


def _list_start(data):
    """Where the list starts (its separator), past "[TTABLE]" or "[TTABLE ]" and its
    version; len(data) when malformed."""
    start = 0
    if bytes(data[:len(_TTABLE)]) == _TTABLE:
        close = len(_TTABLE)
        if close < len(data) and data[close] == 0x20:
            close += 1
        if close + 1 < len(data) and data[close] == 0x5D and data[close + 1] != 0:
            start = close + 2
        else:
            start = len(data)
    return start


def _answer(t, cs, data):
    start = _list_start(data)
    if start >= len(data):
        t._warn(core.WARN_SB_MALFORMED, op.OPT_CHARSET)
    else:
        sep = data[start]
        names = [bytes(n) for n in bytes(data[start + 1:]).split(bytes((sep,))) if len(n) > 0]
        reject = cs.requested and t.role == core.ROLE_SERVER
        found = None
        for name in names:
            if found is None and not reject and _ours(cs, name):
                found = name
        if found is not None:
            t._send_sb(op.OPT_CHARSET, op.CHARSET_ACCEPTED, found, True)
            t._text_event(core.EV_CHARSET, found)
        elif len(names) > 0:
            t._send_sb(op.OPT_CHARSET, op.CHARSET_REJECTED, b"", True)
        else:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_CHARSET)


def _done(t, cs):
    cs.requested = False
    t._text_event(core.EV_CHARSET, b"")


def _on_change(t, state, local, on):
    if local and not on:
        state.requested = False


def _on_sb(t, state, data):
    cs = state
    cmd = data[0] if len(data) > 0 else 0
    # Our request waits for its answer: only while our side is on (which has a state). A
    # request needs our side on, so a side only asked for (set_sb_while_asked()) never has one.
    waiting = t.local_enabled(op.OPT_CHARSET) and cs.requested
    if cmd == op.CHARSET_REQUEST:
        if t._sb_remote(op.OPT_CHARSET):
            _answer(t, cs, data[1:])
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_CHARSET)
    elif cmd == op.CHARSET_ACCEPTED:
        if not waiting:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_CHARSET)
        elif len(data) < 2 or not _ours(cs, bytes(data[1:])):
            # Not one we asked for: malformed, and the request is over with nothing agreed,
            # so the handler hears of it as of a refusal
            t._warn(core.WARN_SB_MALFORMED, op.OPT_CHARSET)
            _done(t, cs)
        else:
            cs.requested = False
            t._text_event(core.EV_CHARSET, data[1:])
    elif cmd == op.CHARSET_REJECTED:
        if not waiting:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_CHARSET)
        elif len(data) != 1:
            t._warn(core.WARN_SB_MALFORMED, op.OPT_CHARSET)
        else:
            _done(t, cs)
    elif cmd == op.CHARSET_TTABLE_IS:
        if waiting:
            t._send_sb(op.OPT_CHARSET, op.CHARSET_TTABLE_REJECTED, b"", True)
            _done(t, cs)
        else:
            t._warn(core.WARN_SB_NOT_ON, op.OPT_CHARSET)
    elif cmd in (op.CHARSET_TTABLE_REJECTED, op.CHARSET_TTABLE_ACK, op.CHARSET_TTABLE_NAK):
        t._warn(core.WARN_SB_NOT_ON, op.OPT_CHARSET)
    else:
        t._warn(core.WARN_SB_MALFORMED, op.OPT_CHARSET)


# min_sb: the lists' length has no limit; 32 is a working minimum.
option = core.Option(op.OPT_CHARSET, 32, _on_change, _on_sb,
                     core.POLICY_LOCAL | core.POLICY_REMOTE)


def request(t):
    """Ask the peer to use one of our character sets."""
    rc = core.ERR
    slot = t._find(op.OPT_CHARSET)
    if slot is not None and not t.ended and t.local_enabled(op.OPT_CHARSET):
        cs = slot.state
        if not cs.requested and len(cs.names) > 0:
            body = bytearray()
            for name in cs.names:
                body.append(_SEP)
                body += name
            rc = t._send_sb(op.OPT_CHARSET, op.CHARSET_REQUEST, body, False)
            if rc == core.OK:
                cs.requested = True
    return rc
