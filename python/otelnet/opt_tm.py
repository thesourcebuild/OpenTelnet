"""
The TM option: Timing Mark (RFC 860). Register it with POLICY_ONE_SHOT: every DO is answered WILL
after the data before it has been returned; Telnet.send_timing_mark() asks the peer.
The twin of src/otelnet_opt_tm.c.
"""

from otelnet import core
from otelnet import opcodes as op

# It has no subnegotiation: every block is malformed.
option = core.Option(op.OPT_TM, 1, None, core.sb_none)
