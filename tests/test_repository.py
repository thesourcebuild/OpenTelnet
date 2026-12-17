"""
Repository records that must agree: the version in version, library.properties, library.json
and python/pyproject.toml; CASES.md listing every test case (the vectors, the procedural tests
and the port tests of both languages); cmake/otelnet_sources.cmake listing every C source;
and no static mutable data in OpenTelnet's C (the library and its ports). CPython only.
"""

import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

# A static function (definition or prototype): a type, then the name, then its parameters
_STATIC_FUNCTION = re.compile(r"^\s*static\s+(?:inline\s+)?(?:\w+[\s*]+)+\w+\s*\(")
# "static const T *p": the T is const, but the pointer p is mutable data all the same
_CONST_TO_MUTABLE_POINTER = re.compile(r"^\s*static\s+const\s+\w+\s*\*\s*(?!const\b)\w+\s*[=;\[]")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as f:
        return f.read()


def test_python_package_licence_is_the_repository_one():
    # The wheel can only take files under python/, so python/LICENSE is a copy of LICENSE
    assert read("python", "LICENSE") == read("LICENSE")


def test_versions_agree():
    # The version file is the one place to change it: scripts/gen_version_header.py writes
    # it into the C header, library.properties, library.json and the Python package, and says
    # when one of them is stale
    script = os.path.join(ROOT, "scripts", "gen_version_header.py")
    assert subprocess.run([sys.executable, script, "--check"]).returncode == 0


def test_cases_md_lists_every_case():
    cases_md = read("CASES.md")
    names = []
    for file in sorted(os.listdir(os.path.join(HERE, "vectors"))):
        if file.endswith(".json"):
            names += [c["name"] for c in json.loads(read("tests", "vectors", file))["cases"]]
    for file in sorted(os.listdir(HERE)):
        if file.startswith("test_otelnet_") and file.endswith(".c"):
            names += re.findall(r'TEST_START\("(\w+)"\)', read("tests", file))
        elif (file.startswith("test_port_") or file == "test_otelnet_core.py") and \
                file.endswith(".py"):
            names += re.findall(r"(?m)^def test_(\w+)\(", read("tests", file))
    missing = sorted(set(n for n in names if "`%s`" % n not in cases_md))
    assert not missing, "CASES.md lacks %s" % missing
    # And the other way: every case CASES.md lists is still run somewhere
    stale = sorted(set(re.findall(r"(?m)^\| `(\w+)` \|", cases_md)) - set(names))
    assert not stale, "CASES.md lists cases no test runs: %s" % stale


def test_sources_list_every_c_file():
    listed = re.findall(r"(?m)^\s+(otelnet_\w+\.c)\s*$", read("cmake", "otelnet_sources.cmake"))
    present = [n for n in os.listdir(os.path.join(ROOT, "src")) if n.endswith(".c")]
    assert sorted(listed) == sorted(present)


def test_sources_list_every_public_header():
    # The headers the install copies: every header of src/ but the library's own and the
    # Arduino port's
    listed = re.findall(r"(?m)^\s+(otelnet\w*\.h)\s*$", read("cmake", "otelnet_sources.cmake"))
    present = [n for n in os.listdir(os.path.join(ROOT, "src")) if n.endswith(".h") and
               n not in ("otelnet_internal.h", "otelnet_arduino.h")]
    assert sorted(listed) == sorted(present)


def test_no_static_mutable_data():
    # Each connection's state is the caller's: a static variable that isn't const would be
    # shared by every connection (and every task)
    found = []
    for folder in ("src", "ports"):
        for dirpath, _, files in os.walk(os.path.join(ROOT, folder)):
            for name in sorted(files):
                if name.endswith((".c", ".cpp", ".h")):
                    path = os.path.join(dirpath, name)
                    with open(path, encoding="utf-8") as f:
                        lines = f.read().splitlines()
                    for number, line in enumerate(lines, 1):
                        if re.match(r"^\s*static\b", line) and \
                                (not re.match(r"^\s*static\s+const\b", line) or
                                 _CONST_TO_MUTABLE_POINTER.match(line)) and \
                                not _STATIC_FUNCTION.match(line) and \
                                not line.rstrip().endswith("\\"):  # OTELNET_MEM_STATIC: the caller's
                            found.append("%s:%d" % (os.path.relpath(path, ROOT), number))
    assert not found, "static mutable data: %s" % found
