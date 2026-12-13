"""
The server role. The twin of src/otelnet_server.c: ECHO, SGA, NAWS, TIMING-MARK and STATUS
with the server's policies, the 9-byte offer, the AYT answer, EC/EL mapping and
end-of-record.

| Option      | The peer's DO (our side) | The peer's WILL (its side) | In the offer |
| ECHO        | accepted                 | refused                    | WILL ECHO    |
| SGA         | accepted                 | accepted                   | WILL SGA     |
| NAWS        | refused                  | accepted                   | DO NAWS      |
| TIMING-MARK | WILL for every DO        | only as our DO's answer    | -            |
| STATUS      | accepted, SEND answered  | refused                    | -            |

Core methods are the server's connection's: ``s.t``.
"""

from otelnet import core
from otelnet import opcodes as op
from otelnet import opt_echo, opt_naws, opt_sga, opt_status, opt_tm

SLOTS = 5
AYT_ANSWER = b"\r\n[Yes]\r\n"

_OFFER = (op.CMD_WILL, op.OPT_ECHO, op.CMD_WILL, op.OPT_SGA, op.CMD_DO, op.OPT_NAWS)


class Server:
    """A server connection (raises ValueError, as Telnet does, for bad arguments or fewer
    than SLOTS options or a subnegotiation buffer below 5 bytes)."""

    def __init__(self, recv, send, flush=None, rx_size=256, sb_size=64, max_options=8):
        self.t = core.Telnet(recv, send, flush, rx_size, sb_size, max_options)
        self.naws = opt_naws.State()
        t = self.t
        ok = max_options >= SLOTS and \
            t.use(opt_echo.option, None, core.POLICY_LOCAL) == core.OK and \
            t.use(opt_sga.option, None, core.POLICY_LOCAL | core.POLICY_REMOTE) == core.OK and \
            t.use(opt_naws.option, self.naws, core.POLICY_REMOTE) == core.OK and \
            t.use(opt_tm.option, None, core.POLICY_ONE_SHOT) == core.OK and \
            t.use(opt_status.option, None, core.POLICY_LOCAL) == core.OK
        if not ok:
            raise ValueError("the server needs %d options and a subnegotiation buffer of 5" % SLOTS)
        t._set_ayt_answer(AYT_ANSWER)
        t.role = core.ROLE_SERVER

    def negotiate(self):
        """Send the offer once: WILL ECHO, WILL SGA, DO NAWS (9 bytes, one send and a flush)."""
        return self.t._offer(_OFFER)

    def set_ayt_answer(self, answer):
        """Set the AYT answer (bytes), sent as data: 0xFF doubled and a bare CR as CR NUL, as
        write() sends it. None or empty: AYT becomes an EV_COMMAND event."""
        self.t._set_ayt_answer(answer)

    def map_ec_el(self, ec, el):
        """Turn EC and EL into the data bytes ec and el: the keys the application's line
        editor takes for them (backspace 0x08 and Ctrl-U 0x15, say). Each is taken as a byte
        (& 0xFF), as C's uint8_t parameters take it."""
        self.t._map_ec_el(ec & 0xFF, el & 0xFF)

    def end_record(self):
        """Send IAC EOR, while our END-OF-RECORD is on."""
        return self.t.send_command(op.CMD_EOR)
