"""
The BINARY option: Binary Transmission (RFC 856). Negotiation only; the core keeps its NVT
mapping in step with every state change, the first negotiation included.
The twin of src/otelnet_opt_binary.c.
"""

from otelnet import core
from otelnet import opcodes as op

# It has no subnegotiation: every block is malformed.
option = core.Option(op.OPT_BINARY, 1, None, core.sb_none)
