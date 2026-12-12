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

POLICIES = {"local": 1, "remote": 2, "both": 3, "one_shot": 4}
OPTIONS = {
    "binary": opt_binary.option, "echo": opt_echo.option, "sga": opt_sga.option,
    "status": opt_status.option, "tm": opt_tm.option, "eor": opt_eor.option,
    "naws": opt_naws.option,
}


def hex_bytes(text):
    return bytes(int(tok, 16) for tok in text.split()) if text else b""


def load_cases():
    cases = []
    folder = _HERE + "/vectors"
    for name in sorted(os.listdir(folder)):
        if name.endswith(".json"):
            with open(folder + "/" + name) as f:
                cases += json.load(f)["cases"]
    return cases


def setup(case):
    c = Case(case.get("chunk", 0), case.get("flush", False), case["setup"])
    for use in case.get("use", []):
        option = use["option"]
        state = None
        if isinstance(option, int):
            opt = core.Option(option, 1)
        else:
            opt = OPTIONS[option]
            if option == "naws":
                state = opt_naws.State()
        assert c.t.use(opt, state, POLICIES[use["policy"]]) == core.OK
    if case.get("give_up", 0) > 0:
        c.t.set_sb_give_up(case["give_up"])
    if "ayt" in case:
        c.srv.set_ayt_answer(hex_bytes(case["ayt"]) or None)
    if "map_ec_el" in case:
        c.srv.map_ec_el(case["map_ec_el"][0], case["map_ec_el"][1])
    return c


def call(c, step):
    name = step["call"]
    args = step.get("args", [])
    data = hex_bytes(step.get("bytes", ""))
    t = c.t
    if name == "request_local":
        rc = t.request_local(args[0], args[1] != 0)
    elif name == "request_remote":
        rc = t.request_remote(args[0], args[1] != 0)
    elif name == "send_command":
        rc = t.send_command(args[0])
    elif name == "send_timing_mark":
        rc = t.send_timing_mark()
    elif name == "send_sb":
        rc = t.send_sb(args[0], data)
    elif name == "write":
        rc = t.write(data)
    elif name == "flush":
        rc = t.flush()
    elif name == "end_record":
        rc = c.srv.end_record()
    elif name == "status_request":
        rc = opt_status.request(t)
    elif name == "naws_set_window":
        rc = opt_naws.set_window(t, args[0], args[1])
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
