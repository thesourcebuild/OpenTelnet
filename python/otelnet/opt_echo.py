"""
The ECHO option: Echo (RFC 857). Negotiation only: OpenTelnet never echoes; the side whose ECHO
is on echoes in its application.
The twin of src/otelnet_opt_echo.c.
"""

from otelnet import core
from otelnet import opcodes as op

# It has no subnegotiation: every block is malformed.
option = core.Option(op.OPT_ECHO, 1, None, core.sb_none)
