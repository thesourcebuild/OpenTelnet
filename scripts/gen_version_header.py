#!/usr/bin/env python3
"""
Write OpenTelnet's version where it is needed, from the version file.

Usage:
    python scripts/gen_version_header.py            write what has changed
    python scripts/gen_version_header.py --check    write nothing; exit 1 if anything is stale

The version file (<project root>/version, "X.Y.Z") is the one place to change the version.
This writes, each only when its content changes:

- src/otelnet_version.h: the version as C macros (otelnet.h includes it)
- library.properties: its version= line (the Arduino library)
- library.json: its "version" line (the PlatformIO library)
- python/otelnet/__init__.py: its __version__ line (the Python package; pyproject.toml takes
  its version from there)

They are tracked in git, so a build that runs no Python (ESP-IDF, the Pico SDK, Arduino) has
them. OpenTelnet's own CMake build runs this when the version file changes; CI and
tests/test_repository.py run it with --check. A CRLF checkout compares equal: files are read
with newline translation and written with LF.
"""

import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
VERSION_FILE = os.path.join(ROOT, "version")
HEADER = os.path.join(ROOT, "src", "otelnet_version.h")
LIBRARY_PROPERTIES = os.path.join(ROOT, "library.properties")
LIBRARY_JSON = os.path.join(ROOT, "library.json")
PYTHON_INIT = os.path.join(ROOT, "python", "otelnet", "__init__.py")


def read(path):
    with open(path, "r", encoding="utf-8") as f:
        return f.read()


def parse_version():
    """(major, minor, patch) from the version file, or exit with a message."""
    text = read(VERSION_FILE).strip()
    m = re.match(r"^(\d+)\.(\d+)\.(\d+)$", text)
    if not m:
        sys.exit("error: %s holds '%s', not <major>.<minor>.<patch>" % (VERSION_FILE, text))
    return int(m.group(1)), int(m.group(2)), int(m.group(3))


def header(major, minor, patch):
    return """/**
 * @file otelnet_version.h
 * @brief OpenTelnet's version. Generated from the version file by
 *        scripts/gen_version_header.py: change the version there, not here.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef OTELNET_VERSION_H
#define OTELNET_VERSION_H

/**
 * @brief Major version. From 1.0, a new major version may change the API; before 1.0, a new
 *        minor version may.
 */
#define OTELNET_VERSION_MAJOR %dU

/** @brief Minor version. */
#define OTELNET_VERSION_MINOR %dU

/** @brief Patch version. */
#define OTELNET_VERSION_PATCH %dU

/** @brief The version as one number, 0xMMmmpp, to compare in the preprocessor. */
#define OTELNET_VERSION_NUMBER                                                                 \\
  ((OTELNET_VERSION_MAJOR << 16) | (OTELNET_VERSION_MINOR << 8) | OTELNET_VERSION_PATCH)

/** @brief The version as text. */
#define OTELNET_VERSION_STRING "%d.%d.%d"

#endif /* OTELNET_VERSION_H */

/*################################### END OF FILE ######################################*/
""" % (major, minor, patch, major, minor, patch)


def with_line(text, pattern, line, path):
    """text with the line matching pattern (one, at a line's start) replaced by line."""
    new, count = re.subn(pattern, line, text, count=1, flags=re.M)
    if count != 1:
        sys.exit("error: %s has no line matching %s" % (path, pattern))
    return new


def outputs(version):
    """Each output file and the content it should have."""
    major, minor, patch = version
    text = "%d.%d.%d" % version
    return [
        (HEADER, header(major, minor, patch)),
        (LIBRARY_PROPERTIES, with_line(read(LIBRARY_PROPERTIES), r"^version=.*$",
                                       "version=" + text, LIBRARY_PROPERTIES)),
        (LIBRARY_JSON, with_line(read(LIBRARY_JSON), r'^  "version": ".*",$',
                                 '  "version": "%s",' % text, LIBRARY_JSON)),
        (PYTHON_INIT, with_line(read(PYTHON_INIT), r"^__version__ = .*$",
                                '__version__ = "%s"' % text, PYTHON_INIT)),
    ]


def main():
    check = sys.argv[1:] == ["--check"]
    if sys.argv[1:] and not check:
        sys.exit("usage: %s [--check]" % os.path.basename(sys.argv[0]))
    version = parse_version()
    stale = []
    for path, content in outputs(version):
        old = read(path) if os.path.exists(path) else None
        if old != content:
            stale.append(os.path.relpath(path, ROOT))
            if not check:
                with open(path, "w", encoding="utf-8", newline="\n") as f:
                    f.write(content)
        elif not check and os.path.getmtime(path) < os.path.getmtime(VERSION_FILE):
            # Up to date but older than the version file: a build comparing the two times
            # doesn't run this again.
            os.utime(path, None)
    if check:
        if stale:
            print("Not version %d.%d.%d (run scripts/gen_version_header.py): %s"
                  % (version + (", ".join(stale),)), file=sys.stderr)
        status = 1 if stale else 0
    else:
        for path in stale:
            print("gen_version_header: wrote %s (%d.%d.%d)" % ((path,) + version))
        status = 0
    return status


if __name__ == "__main__":
    sys.exit(main())
