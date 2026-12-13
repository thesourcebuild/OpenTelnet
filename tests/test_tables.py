"""
The C library and the Python twin must agree on every public number and name: the codes of
otelnet_opcodes.h, the event types, warning codes, policies, roles and results of
otelnet_core.h, and the name tables. This test reads the C sources and compares them with
the Python modules, entry by entry. CPython only (it parses C).
"""

import importlib
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "python"))

from otelnet import core  # noqa: E402
from otelnet import opcodes as op  # noqa: E402


def read(name):
    with open(os.path.join(ROOT, "src", name), encoding="utf-8") as f:
        return f.read()


def c_defines(text, prefix):
    """{NAME: value} of '#define <prefix>NAME <number>U' lines."""
    found = {}
    pattern = r"^#define %s(\w+)\s+\(?(-?(?:0x[0-9A-Fa-f]+|\d+))U?\)?" % prefix
    for m in re.finditer(pattern, text, re.M):
        found[m.group(1)] = int(m.group(2), 0)
    return found


def c_enum(text, enum_name):
    """{NAME: value} of a typedef enum's members, numbered from 0 as C does."""
    body = re.search(r"typedef enum \{([^{}]*)\} %s;" % enum_name, text).group(1)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    values = {}
    nxt = 0
    for item in body.split(","):
        item = item.strip()
        if item:
            name, _, value = item.partition("=")
            nxt = int(value.strip(), 0) if value.strip() else nxt
            values[name.strip()] = nxt
            nxt += 1
    return values


def c_table(text, name):
    body = re.search(r"static const char \*const %s\[\] = \{(.*?)\};" % name, text, re.S).group(1)
    items = []
    for tok in re.finditer(r'"([^"]*)"|\bNULL\b|OTELNET_UNASSIGNED', body):
        items.append(tok.group(1) if tok.group(1) is not None else None)
    return items


def test_opcodes_match():
    defines = c_defines(read("otelnet_opcodes.h"), "OTELNET_")
    assert len(defines) > 250
    for name, value in defines.items():
        assert getattr(op, name) == value, name


def test_name_tables_match():
    src = read("otelnet_opcodes.c")
    pairs = (
        ("s_command_names", op._COMMAND_NAMES),
        ("s_option_names", op._OPTION_NAMES),
        ("s_option_names_138", op._OPTION_NAMES_138),
        ("s_slc_names", op._SLC_NAMES),
        ("s_auth_type_names", op._AUTH_TYPE_NAMES),
        ("s_encrypt_type_names", op._ENCRYPT_TYPE_NAMES),
    )
    for c_name, py_table in pairs:
        assert tuple(c_table(src, c_name)) == tuple(py_table), c_name
    warnings = c_table(read("otelnet_core.c"), "s_warning_names")
    assert tuple(op.UNASSIGNED if w is None else w for w in warnings) == core._WARNING_NAMES


def test_core_enums_match():
    text = read("otelnet_core.h")
    for name, value in c_enum(text, "otelnet_event_type_t").items():
        assert getattr(core, name[len("OTELNET_"):]) == value, name
    for name, value in c_enum(text, "otelnet_warning_t").items():
        assert getattr(core, name[len("OTELNET_"):]) == value, name
    for name, value in c_defines(text, "OTELNET_").items():
        assert getattr(core, name) == value, name


def test_other_constants_match():
    """The numbers outside otelnet_opcodes.h and otelnet_core.h that both sides have: the RFC
    1143 states and the offer's bound (otelnet_internal.h), the roles' option slots, and
    LINEMODE's mask size and known modes."""
    from otelnet import client as client_mod
    from otelnet import opt_linemode
    from otelnet import server as server_mod

    internal = c_defines(read("otelnet_internal.h"), "OTELNET_")
    for name in ("Q_NO", "Q_YES", "Q_WANTNO", "Q_WANTYES", "Q_STATE", "Q_STARTED", "Q_REPORTED",
                 "Q_OPPOSITE"):
        assert getattr(core, name) == internal[name], name
    assert core.OFFER_MAX == internal["I_OFFER_MAX"]
    assert server_mod.SLOTS == c_defines(read("otelnet_server.h"), "OTELNET_")["SERVER_SLOTS"]
    assert client_mod.SLOTS == c_defines(read("otelnet_client.h"), "OTELNET_")["CLIENT_SLOTS"]
    linemode_h = read("otelnet_opt_linemode.h")
    assert opt_linemode.FORWARDMASK_SIZE == \
        c_defines(linemode_h, "OTELNET_LM_")["FORWARDMASK_SIZE"]
    known = re.search(r"#define OTELNET_LM_MODE_KNOWN\s*\\?\s*\(([^)]*)\)", linemode_h).group(1)
    flags = 0
    for name in re.findall(r"OTELNET_(LM_MODE_\w+)", known):
        flags |= getattr(op, name)
    assert opt_linemode.MODE_KNOWN == flags


def test_event_fields_match():
    """Python's Event has C's otelnet_event_t members as <member>_<field>; a pointer and
    length (otelnet_bytes_t) are one bytes field."""
    text = read("otelnet_core.h")
    body = re.search(r"typedef struct \{\s*otelnet_event_type_t type;(.*?)\} otelnet_event_t;",
                     text, re.S).group(1)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    names = ["type"]
    for m in re.finditer(r"struct \{([^{}]*)\}\s*(\w+);|(\w+)\s+(\w+);", body):
        if m.group(1) is not None:
            for field in re.finditer(r"\w+\s+(\w+);", m.group(1)):
                names.append(m.group(2) + "_" + field.group(1))
        else:
            names.append(m.group(4))
    assert sorted(names) == sorted(vars(core.Event(0))), sorted(
        set(names) ^ set(vars(core.Event(0))))


def test_stubs_match_modules():
    """Each .pyi names exactly the module's public names (PEP 561 stubs)."""
    pkg = os.path.join(ROOT, "python", "otelnet")
    for file in sorted(os.listdir(pkg)):
        if file.endswith(".pyi") and file != "__init__.pyi":
            mod = importlib.import_module("otelnet." + file[:-4])
            with open(os.path.join(pkg, file), encoding="utf-8") as f:
                stub = f.read()
            # Declarations must exist in the module; "Name = ..." are the stub's own type
            # aliases (Recv, Handler, ...), which only type checkers see.
            declared = set(re.findall(r"^(?:def |class )([A-Za-z]\w*)", stub, re.M))
            declared |= set(re.findall(r"^([A-Za-z]\w*)\s*:", stub, re.M))
            aliases = set(re.findall(r"^([A-Za-z]\w*)\s*=", stub, re.M))
            public = {n for n in vars(mod) if not n.startswith("_")}
            imported = {n for n in public if type(getattr(mod, n)).__name__ == "module"}
            missing = public - imported - declared
            extra = {n for n in declared if not hasattr(mod, n)} | (aliases & public)
            assert not missing, "%s lacks %s" % (file, sorted(missing))
            assert not extra, "%s names %s, which the module hasn't" % (file, sorted(extra))


def test_stub_classes_match_their_classes():
    """Inside each class of a .pyi: the public methods are the class's, and each declared
    attribute exists on an instance (where one can be made without arguments, or Event's
    type; never a port's, which wraps a socket)."""
    pkg = os.path.join(ROOT, "python", "otelnet")
    for file in sorted(os.listdir(pkg)):
        if file.endswith(".pyi") and file != "__init__.pyi":
            mod = importlib.import_module("otelnet." + file[:-4])
            with open(os.path.join(pkg, file), encoding="utf-8") as f:
                stub = f.read()
            for m in re.finditer(r"(?m)^class (\w+)\b[^\n]*:\n((?:(?:    [^\n]*)?\n)+)", stub):
                name, body = m.group(1), m.group(2)
                cls = getattr(mod, name)
                methods = set(re.findall(r"(?m)^    def ([A-Za-z]\w*)\(", body))
                actual = {n for n, v in vars(cls).items() if not n.startswith("_") and
                          (callable(v) or isinstance(v, (staticmethod, classmethod, property)))}
                where = "%s: class %s" % (file, name)
                assert methods == actual, "%s: methods %s" % (where, sorted(methods ^ actual))
                instance = None
                for args in ((), (0,)) if not file.startswith("port_") else ():
                    if instance is None:
                        try:
                            instance = cls(*args)
                        except TypeError:
                            instance = None
                if instance is not None:
                    for attr in re.findall(r"(?m)^    ([A-Za-z]\w*)\s*:", body):
                        assert hasattr(instance, attr), "%s lacks attribute %s" % (where, attr)
