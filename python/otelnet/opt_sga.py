"""
The SGA option: Suppress Go Ahead (RFC 858). Negotiation only: OpenTelnet never sends GA.
The twin of src/otelnet_opt_sga.c.
"""

from otelnet import core
from otelnet import opcodes as op

# It has no subnegotiation: every block is malformed.
option = core.Option(op.OPT_SGA, 1, None, core.sb_none)
