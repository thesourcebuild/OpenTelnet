"""
The EOR option: End of Record (RFC 885). Negotiation only: IAC EOR is an EV_EOR event while the
peer's side is on; send_command(CMD_EOR) sends one while ours is.
The twin of src/otelnet_opt_eor.c.
"""

from otelnet import core
from otelnet import opcodes as op

# It has no subnegotiation: every block is malformed.
option = core.Option(op.OPT_EOR, 1, None, core.sb_none)
