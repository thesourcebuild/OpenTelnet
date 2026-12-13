"""
The NEW-ENVIRON option (RFC 1572), and the old ENVIRON option (RFC 1408) it replaced, with
RFC 1571's rules for peers that swap VAR and VALUE. The twin of src/otelnet_opt_environ.c:
both options share this code; ``opt`` names which one a call is for. Each needs a State of
its own (the two may share vars): an IS sent for one doesn't open INFO for the other, and
RFC 1571's swapped VAR and VALUE are the old ENVIRON's alone.

- The peer's side (a server): as soon as the peer's side turns on, SEND goes out asking for
  everything (the old ENVIRON only while the peer's NEW-ENVIRON is off). request() asks for
  named variables, all VARs or all USERVARs. Each IS or INFO is checked whole, then gives
  one EV_ENVIRON per variable, numbered by env_index and env_count; an empty one gives one
  event with env_count 0.
- Our side (a client): State.vars lists our variables. A SEND is answered with IS in the
  order it asks; a named variable we don't have goes back with no VALUE ("undefined").
  info() sends a change, only after an IS has gone out.
- The old ENVIRON: as a client, a SEND holding a VALUE means the server swaps VAR and VALUE;
  as a server, each IS or INFO goes through RFC 1571's tests in order. Once found, the swap
  holds from then on.
"""

from otelnet import core
from otelnet import opcodes as op

_WELL_KNOWN = (b"USER", b"JOB", b"ACCT", b"PRINTER", b"SYSTEMTYPE", b"DISPLAY")
_TYPES = (op.ENV_VAR, op.ENV_VALUE, op.ENV_USERVAR)


class Var:
    """One environment variable: kind (ENV_USERVAR, or anything else for ENV_VAR), name and
    value (bytes); undefined: sent with no VALUE (in an INFO: it is gone)."""

    def __init__(self, kind, name, value=b"", undefined=False):
        self.kind = kind
        self.name = name
        self.value = value
        self.undefined = undefined


class State:
    """Environment state: our variables, in the order an IS lists them."""

    def __init__(self, vars=()):
        self.vars = list(vars)
        self.is_sent = False
        self.reversed = False


def _swap(code, reversed):
    out = code
    if reversed and code == op.ENV_VAR:
        out = op.ENV_VALUE
    elif reversed and code == op.ENV_VALUE:
        out = op.ENV_VAR
    return out


def _kind(var):
    return op.ENV_USERVAR if var.kind == op.ENV_USERVAR else op.ENV_VAR


def _put_text(msg, text):
    for b in text:
        if b <= op.ENV_USERVAR:
            msg.append(op.ENV_ESC)
        msg.append(b)


def _put_var(msg, var, reversed):
    msg.append(_swap(_kind(var), reversed))
    _put_text(msg, var.name)
    if not var.undefined:
        msg.append(_swap(op.ENV_VALUE, reversed))
        _put_text(msg, var.value)


def _send(t, opt, cmd, body, decoder):
    """IAC SB opt cmd body IAC SE (body already ESC-escaped; IAC doubled here)."""
    return t._send_sb(opt, cmd, body, decoder)


def _valid(data, reversed, send):
    """Check a SEND list, or an IS or INFO: (ok, the number of types)."""
    ok = True
    in_var = False
    in_value = False
    count = 0
    i = 0
    while ok and i < len(data):
        code = _swap(data[i], reversed)
        if data[i] == op.ENV_ESC:
            ok = in_var and i + 1 < len(data)
            i += 2
        elif code in (op.ENV_VAR, op.ENV_USERVAR):
            ok = count < 0xFFFF
            count += 1
            in_var = True
            in_value = False
            i += 1
        elif code == op.ENV_VALUE:
            ok = not send and in_var and not in_value
            in_value = True
            i += 1
        else:
            ok = in_var
            i += 1
    return ok, count


def _has_value_code(data):
    found = False
    i = 0
    while not found and i < len(data):
        if data[i] == op.ENV_ESC:
            i += 2
        else:
            found = data[i] == op.ENV_VALUE
            i += 1
    return found


def _unescape(data, i):
    """A name or a value from i, ESC removed, up to the next type or the end: (text, i)."""
    out = bytearray()
    end = False
    while not end and i < len(data):
        b = data[i]
        if b == op.ENV_ESC and i + 1 < len(data):
            out.append(data[i + 1])
            i += 2
        elif b in _TYPES:
            end = True
        else:
            out.append(b)
            i += 1
    return bytes(out), i


def _detect(data):
    """RFC 1571, section 3: whether the client swaps VAR and VALUE."""
    verdict = None
    if len(data) == 0 or data[0] == op.ENV_VAR:
        verdict = False
    elif data[0] == op.ENV_VALUE:
        verdict = True
    if verdict is None:
        two_var = two_value = empty_var = empty_value = known_var = known_value = False
        nvar = nvalue = nuser = 0
        prev = -1
        start = 0
        i = 0
        done = False
        while not done:
            is_type = False
            if i >= len(data):
                done = True
            elif data[i] == op.ENV_ESC:
                i += 2
            elif data[i] in _TYPES:
                is_type = True
            else:
                i += 1
            if done or is_type:
                text = bytes(data[start:min(i, len(data))])
                if prev == op.ENV_VAR:
                    empty_var = empty_var or len(text) == 0
                    known_var = known_var or text in _WELL_KNOWN
                elif prev == op.ENV_VALUE:
                    empty_value = empty_value or len(text) == 0
                    known_value = known_value or text in _WELL_KNOWN
            if is_type:
                code = data[i]
                two_var = two_var or (prev == op.ENV_VAR and code == op.ENV_VAR)
                two_value = two_value or (prev == op.ENV_VALUE and code == op.ENV_VALUE)
                if code == op.ENV_VAR:
                    nvar += 1
                elif code == op.ENV_VALUE:
                    nvalue += 1
                elif prev != op.ENV_USERVAR:
                    nuser += 1
                prev = code
                i += 1
                start = i
        if two_var:
            verdict = False
        elif two_value:
            verdict = True
        elif empty_value:
            verdict = False
        elif empty_var:
            verdict = True
        elif nvar + nuser == nvalue:
            verdict = False
        elif nvalue + nuser == nvar:
            verdict = True
        elif known_var:
            verdict = False
        else:
            verdict = known_value
    return verdict


def _find(env, kind, name):
    found = None
    for var in env.vars:
        if found is None and _kind(var) == kind and bytes(var.name) == name:
            found = var
    return found


def _put_all(msg, env, kind, reversed):
    for var in env.vars:
        if kind is None or _kind(var) == kind:
            _put_var(msg, var, reversed)


def _answer(t, opt, env, data):
    reversed = opt == op.OPT_ENVIRON and env.reversed
    if opt == op.OPT_ENVIRON and _has_value_code(data):
        reversed = True
    ok, _ = _valid(data, reversed, True)
    if not ok:
        t._warn(core.WARN_SB_MALFORMED, opt)
    else:
        if opt == op.OPT_ENVIRON:
            env.reversed = reversed
        body = bytearray()
        if len(data) == 0:
            _put_all(body, env, None, reversed)
        i = 0
        while i < len(data):
            kind = _swap(data[i], reversed)
            name, i = _unescape(data, i + 1)
            if len(name) == 0:
                _put_all(body, env, kind, reversed)
            else:
                var = _find(env, kind, name)
                if var is None:
                    var = Var(kind, name, b"", True)
                _put_var(body, var, reversed)
        if _send(t, opt, op.SB_IS, body, True) == core.OK:
            env.is_sent = True


def _events(t, opt, cmd, data, reversed, count):
    if count == 0:
        ev = core.Event(core.EV_ENVIRON)
        ev.env_option = opt
        ev.env_cmd = cmd
        t._emit(ev)
    i = 0
    index = 0
    while i < len(data) and not t.ended:
        ev = core.Event(core.EV_ENVIRON)
        ev.env_option = opt
        ev.env_cmd = cmd
        ev.env_kind = _swap(data[i], reversed)
        ev.env_index = index
        ev.env_count = count
        ev.env_name, i = _unescape(data, i + 1)
        if i < len(data) and _swap(data[i], reversed) == op.ENV_VALUE:
            ev.env_has_value = True
            ev.env_value, i = _unescape(data, i + 1)
        t._emit(ev)
        index += 1


def _receive(t, opt, env, cmd, data):
    reversed = False
    if opt == op.OPT_ENVIRON:
        reversed = env.reversed or _detect(data)
    ok, count = _valid(data, reversed, False)
    if not ok:
        t._warn(core.WARN_SB_MALFORMED, opt)
    else:
        if opt == op.OPT_ENVIRON:
            env.reversed = reversed
        _events(t, opt, cmd, data, reversed, count)


def _on_change_for(opt):
    def on_change(t, state, local, on):
        if on and state is not None:
            if opt == op.OPT_ENVIRON:
                state.reversed = False
            if local:
                state.is_sent = False
        if not local and on and \
                (opt == op.OPT_NEW_ENVIRON or not t.remote_enabled(op.OPT_NEW_ENVIRON)):
            t._send_sb(opt, op.SB_SEND, b"", True)
    return on_change


def _on_sb_for(opt):
    def on_sb(t, state, data):
        if len(data) >= 1 and data[0] == op.SB_SEND:
            if t._sb_local(opt):
                _answer(t, opt, state, data[1:])
            else:
                t._warn(core.WARN_SB_NOT_ON, opt)
        elif len(data) >= 1 and data[0] in (op.SB_IS, op.SB_INFO):
            if t._sb_remote(opt):
                _receive(t, opt, state, data[0], data[1:])
            else:
                t._warn(core.WARN_SB_NOT_ON, opt)
        else:
            t._warn(core.WARN_SB_MALFORMED, opt)
    return on_sb


# min_sb: the variables' length has no limit; 32 is a working minimum.
new_option = core.Option(op.OPT_NEW_ENVIRON, 32, _on_change_for(op.OPT_NEW_ENVIRON),
                         _on_sb_for(op.OPT_NEW_ENVIRON), core.POLICY_LOCAL)
old_option = core.Option(op.OPT_ENVIRON, 32, _on_change_for(op.OPT_ENVIRON),
                         _on_sb_for(op.OPT_ENVIRON), core.POLICY_LOCAL | core.POLICY_REMOTE)


def request(t, opt, vars=()):
    """Ask the peer for variables (each Var's kind and name; an empty name asks for all of
    that kind); none asks for everything."""
    rc = core.ERR
    slot = t._find(opt)
    if slot is not None and opt in (op.OPT_NEW_ENVIRON, op.OPT_ENVIRON) and not t.ended and \
            t.remote_enabled(opt):
        reversed = opt == op.OPT_ENVIRON and slot.state is not None and slot.state.reversed
        body = bytearray()
        for var in vars:
            body.append(_swap(_kind(var), reversed))
            _put_text(body, var.name)
        rc = _send(t, opt, op.SB_SEND, body, False)
    return rc


def info(t, opt, var):
    """Tell the peer one of our variables changed (or, undefined, is gone)."""
    rc = core.ERR
    slot = t._find(opt)
    if slot is not None and opt in (op.OPT_NEW_ENVIRON, op.OPT_ENVIRON) and var is not None \
            and not t.ended and t.local_enabled(opt) and slot.state.is_sent:
        body = bytearray()
        _put_var(body, var, opt == op.OPT_ENVIRON and slot.state.reversed)
        rc = _send(t, opt, op.SB_INFO, body, False)
    return rc
