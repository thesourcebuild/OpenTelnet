"""
OpenTelnet: the Telnet protocol (RFC 854, RFC 1143) and its options, for servers and
clients, on CPython and MicroPython. The twin of OpenTelnet's C library.

This package imports nothing by itself: import what you use, so a board that carries only
some option modules still imports ``otelnet``::

    from otelnet import core, server
    from otelnet import opt_naws
"""

# The package's version: generated from the version file by scripts/gen_version_header.py.
__version__ = "0.1.10"
