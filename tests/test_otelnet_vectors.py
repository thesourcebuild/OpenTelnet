"""
Runs the shared test vectors (the JSON files in tests/vectors) on the Python twin, as
tests/test_otelnet_vectors.c runs them on the C library. Runs under pytest and MicroPython.
"""

import json
import os
import sys

_HERE = __file__.replace("\\", "/").rsplit("/", 1)[0] if "/" in __file__.replace("\\", "/") else "."
sys.path.insert(0, _HERE)

from harness import Case  # noqa: E402
from otelnet import core  # noqa: E402
from otelnet import opcodes as op  # noqa: E402
from otelnet import opt_binary, opt_echo, opt_eor, opt_naws, opt_sga, opt_status, opt_tm  # noqa: E402
from otelnet import opt_charset, opt_comport, opt_environ, opt_lflow, opt_linemode  # noqa: E402
from otelnet import opt_tspeed, opt_ttype, opt_xdisploc  # noqa: E402
from otelnet import opt_gmcp, opt_mssp, opt_zmp  # noqa: E402

POLICIES = {"local": 1, "remote": 2, "both": 3, "one_shot": 4}
OPTIONS = {
    "binary": opt_binary.option, "echo": opt_echo.option, "sga": opt_sga.option,
    "status": opt_status.option, "tm": opt_tm.option, "ttype": opt_ttype.option,
    "eor": opt_eor.option, "naws": opt_naws.option, "tspeed": opt_tspeed.option,
    "lflow": opt_lflow.option, "linemode": opt_linemode.option,
    "xdisploc": opt_xdisploc.option, "environ": opt_environ.old_option,
    "new_environ": opt_environ.new_option, "charset": opt_charset.option,
    "comport": opt_comport.option, "mssp": opt_mssp.option, "gmcp": opt_gmcp.option,
    "zmp": opt_zmp.option,
}
ENV_KINDS = {"VAR": op.ENV_VAR, "USERVAR": op.ENV_USERVAR}


def hex_bytes(text):
    return bytes(int(tok, 16) for tok in text.split()) if text else b""


def latin1(text):
    return bytes(ord(ch) for ch in text)


def env_vars(entries):
    """Vars from [kind, name, value or null], or [kind, name] for a request."""
    out = []
    for e in entries:
        value = e[2] if len(e) > 2 else ""
        out.append(opt_environ.Var(ENV_KINDS[e[0]], latin1(e[1]), latin1(value or ""),
                                   len(e) > 2 and e[2] is None))
    return out


def load_cases():
    cases = []
    folder = _HERE + "/vectors"
    for name in sorted(os.listdir(folder)):
        if name.endswith(".json"):
            with open(folder + "/" + name) as f:
                cases += json.load(f)["cases"]
    return cases


def state_for(case, name):
    state = None
    linemode = case.get("linemode", {})
    if name == "naws":
        state = opt_naws.State()
    elif name == "ttype":
        state = opt_ttype.State([latin1(n) for n in case.get("ttype", [])])
    elif name == "tspeed":
        speed = case.get("tspeed", [0, 0])
        state = opt_tspeed.State(speed[0], speed[1])
    elif name == "xdisploc":
        state = opt_xdisploc.State(latin1(case["xdisploc"]) if "xdisploc" in case else b"")
    elif name in ("new_environ", "environ"):
        state = opt_environ.State(env_vars(case.get("environ", [])))
    elif name == "charset":
        state = opt_charset.State([latin1(n) for n in case.get("charset", [])])
    elif name == "mssp":
        state = opt_mssp.State([(latin1(n), latin1(v)) for n, v in case.get("mssp", [])])
    elif name == "lflow" and "lflow" in case:
        state = opt_lflow.State(case["lflow"])
    elif name == "linemode":
        slc = None
        if "slc" in linemode:
            slc = [(0, 0)] * op.SLC_COUNT
            for f, flags, value in linemode["slc"]:
                slc[f - 1] = (flags, value)
        state = opt_linemode.State(linemode.get("mode", 0), slc)
    elif name == "comport":
        state = opt_comport.State()
    return state


def setup(case):
    c = Case(case.get("chunk", 0), case.get("flush", False), case["setup"],
             case.get("sb_size", 0))
    for use in case.get("use", []):
        option = use["option"]
        state = None
        if isinstance(option, int):
            opt = core.Option(option, 1)
        else:
            opt = OPTIONS[option]
            state = state_for(case, option)
        assert c.t.use(opt, state, POLICIES[use["policy"]]) == core.OK, "use " + str(option)
    if case.get("give_up", 0) > 0:
        c.t.set_sb_give_up(case["give_up"])
    c.t.set_sb_while_asked(case.get("sb_while_asked", False))
    c.t.set_text_input(case.get("text_input", False))
    if "ayt" in case:
        c.srv.set_ayt_answer(hex_bytes(case["ayt"]) or None)
    if "map_ec_el" in case:
        c.srv.map_ec_el(case["map_ec_el"][0], case["map_ec_el"][1])
    return c


def call(c, step):
    name = step["call"]
    a = step.get("args", []) + [0, 0, 0, 0]
    data = hex_bytes(step.get("bytes", ""))
    t = c.t
    if name == "request_local":
        rc = t.request_local(a[0], a[1] != 0)
    elif name == "request_remote":
        rc = t.request_remote(a[0], a[1] != 0)
    elif name == "local_enabled":
        rc = 1 if t.local_enabled(a[0]) else 0
    elif name == "remote_enabled":
        rc = 1 if t.remote_enabled(a[0]) else 0
    elif name == "send_command":
        rc = t.send_command(a[0])
    elif name == "send_timing_mark":
        rc = t.send_timing_mark()
    elif name == "send_sb":
        rc = t.send_sb(a[0], data)
    elif name == "write":
        rc = t.write(data)
    elif name == "gmcp_send":
        rc = opt_gmcp.send(t, latin1(step["text"]), data)
    elif name == "zmp_send":
        rc = opt_zmp.send(t, [latin1(a) for a in step.get("strings", [])])
    elif name == "write_text":
        rc = t.write_text(data)
    elif name == "set_text_input":
        t.set_text_input(a[0] != 0)
        rc = 0
    elif name == "flush":
        rc = t.flush()
    elif name == "server_negotiate":
        rc = c.srv.negotiate()
    elif name == "end_record":
        rc = c.srv.end_record()
    elif name == "status_request":
        rc = opt_status.request(t)
    elif name == "naws_set_window":
        rc = opt_naws.set_window(t, a[0], a[1])
    elif name == "ttype_request":
        rc = opt_ttype.request(t)
    elif name == "tspeed_request":
        rc = opt_tspeed.request(t)
    elif name == "xdisploc_request":
        rc = opt_xdisploc.request(t)
    elif name == "environ_request":
        rc = opt_environ.request(t, a[0], env_vars(step.get("vars", [])))
    elif name == "environ_info":
        rc = opt_environ.info(t, a[0], env_vars(step.get("vars", []))[0])
    elif name == "charset_request":
        rc = opt_charset.request(t)
    elif name == "lflow_send":
        rc = opt_lflow.send(t, a[0])
    elif name == "lflow_set_restart":
        rc = opt_lflow.set_restart(t, a[0])
    elif name == "comport_send":
        rc = opt_comport.send(t, a[0], a[1] & 0xFFFFFFFF)
    elif name == "comport_confirm":
        rc = opt_comport.confirm(t, a[0], a[1] & 0xFFFFFFFF)
    elif name == "comport_notify":
        rc = opt_comport.notify(t, a[0], a[1])
    elif name == "comport_flow":
        rc = opt_comport.flow(t, a[0] != 0)
    elif name == "comport_signature":
        rc = opt_comport.signature(t, data)
    elif name == "linemode_set_mode":
        rc = opt_linemode.set_mode(t, a[0])
    elif name == "linemode_mode":
        rc = opt_linemode.mode(t)
    elif name == "linemode_set_slc":
        rc = opt_linemode.set_slc(t, a[0], a[1], a[2])
    elif name == "linemode_get_slc":
        entry = opt_linemode.get_slc(t, a[0])
        rc = core.ERR if entry is None else (entry[0] << 8) | entry[1]
    elif name == "linemode_import":
        rc = opt_linemode.import_slc(t, a[0] != 0)
    elif name == "linemode_forwardmask":
        rc = opt_linemode.forwardmask(t, data)
    elif name == "linemode_forwards":
        rc = 1 if opt_linemode.forwards(t, a[0]) else 0
    elif name == "linemode_trap":
        cmd, flags = opt_linemode.trap(t, a[0])
        rc = (cmd << 8) | flags if cmd != 0 else 0
    elif name == "client_negotiate":
        rc = c.cli.negotiate()
    elif name == "client_send_line":
        rc = c.cli.send_line(data)
    elif name == "client_send_key":
        rc = c.cli.send_key(a[0])
    elif name == "client_send_command":
        rc = c.cli.send_command(a[0])
    elif name == "client_set_window":
        rc = c.cli.set_window(a[0], a[1])
    elif name == "client_local_echo":
        rc = 1 if c.cli.local_echo() else 0
    elif name == "client_line_mode":
        rc = 1 if c.cli.line_mode() else 0
    else:
        raise AssertionError("unknown call " + name)
    return rc


def run_case(case):
    c = setup(case)
    for i, step in enumerate(case["steps"]):
        where = "%s step %d" % (case["name"], i + 1)
        data = b""
        if "call" in step:
            rc = call(c, step)
            assert rc == step.get("rc", 0), "%s: rc %d" % (where, rc)
        else:
            data = c.decode(hex_bytes(step["in"]) * step.get("repeat", 1))
            assert data is not None, where + ": ERR"
        assert data == hex_bytes(step.get("data", "")), "%s: data%s" % (where, " ".join(
            "%02X" % b for b in data))
        out = c.sent()
        assert out == hex_bytes(step.get("out", "")), "%s: out %s" % (where, " ".join(
            "%02X" % b for b in out))
        events = c.take_events()
        assert events == step.get("events", ""), "%s: events %s" % (where, events)
        if "flushes" in step:
            assert c.fake.flushes == step["flushes"], "%s: flushes %d" % (where, c.fake.flushes)


def test_vectors():
    failures = []
    cases = load_cases()
    for case in cases:
        try:
            run_case(case)
        except AssertionError as e:
            failures.append(str(e))
    for f in failures:
        print("  FAIL: " + f)
    print("  %d vector cases, %d failed" % (len(cases), len(failures)))
    assert not failures, failures[0]


if __name__ == "__main__":
    try:
        test_vectors()
        print("1 tests, 0 failures")
        sys.exit(0)
    except AssertionError:
        print("1 tests, 1 failures")
        sys.exit(1)
