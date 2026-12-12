"""
Repository records that must agree: the version in version, library.properties and
python/pyproject.toml, and CASES.md listing every test case (the vectors and the procedural
tests of both languages). CPython only.
"""

import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as f:
        return f.read()


def test_versions_agree():
    version = read("version").strip()
    assert re.match(r"^\d+\.\d+\.\d+$", version)
    assert re.search(r"(?m)^version=%s\s*$" % re.escape(version), read("library.properties"))
    assert re.search(r'(?m)^version = "%s"\s*$' % re.escape(version),
                     read("python", "pyproject.toml"))


def test_cases_md_lists_every_case():
    cases_md = read("CASES.md")
    names = []
    for file in sorted(os.listdir(os.path.join(HERE, "vectors"))):
        if file.endswith(".json"):
            names += [c["name"] for c in json.loads(read("tests", "vectors", file))["cases"]]
    for file in sorted(os.listdir(HERE)):
        if file.startswith("test_otelnet_") and file.endswith(".c"):
            names += re.findall(r'TEST_START\("(\w+)"\)', read("tests", file))
    missing = [n for n in names if "`%s`" % n not in cases_md]
    assert not missing, "CASES.md lacks %s" % missing
