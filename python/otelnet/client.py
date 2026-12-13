"""
The client role. The twin of src/otelnet_client.c: ECHO, SGA, TIMING-MARK and STATUS with
the client's policies, the offer, local echo and line mode, and the keys, lines and commands
it sends.

| Option      | The peer's DO (our side) | The peer's WILL (its side)         |
| ECHO        | refused                  | accepted: the server echoes        |
| SGA         | accepted                 | accepted                           |
| TIMING-MARK | WILL for every DO        | only as our DO's answer            |
| STATUS      | accepted, SEND answered  | accepted, so we may request its IS |

The application registers the options that carry its values for our side (POLICY_LOCAL),
each with its state. Core and option functions are the client's connection's: ``c.t``.
"""

from otelnet import core
from otelnet import opcodes as op
from otelnet import opt_echo, opt_linemode, opt_naws, opt_sga, opt_status, opt_tm

SLOTS = 4

_VALUES = (op.OPT_NAWS, op.OPT_TTYPE, op.OPT_TSPEED, op.OPT_XDISPLOC, op.OPT_NEW_ENVIRON,
           op.OPT_LINEMODE, op.OPT_LFLOW, op.OPT_COM_PORT)
_CRLF = bytes((op.NVT_CR, op.NVT_LF))


class Client:
    """A client connection (raises ValueError, as Telnet does, for bad arguments, fewer than
    SLOTS options or a subnegotiation buffer below 2 bytes)."""

    def __init__(self, recv, send, flush=None, rx_size=256, sb_size=64, max_options=8):
        self.t = core.Telnet(recv, send, flush, rx_size, sb_size, max_options)
        t = self.t
        both = core.POLICY_LOCAL | core.POLICY_REMOTE
        ok = max_options >= SLOTS and \
            t.use(opt_echo.option, None, core.POLICY_REMOTE) == core.OK and \
            t.use(opt_sga.option, None, both) == core.OK and \
            t.use(opt_tm.option, None, core.POLICY_ONE_SHOT) == core.OK and \
            t.use(opt_status.option, None, both) == core.OK
        if not ok:
            raise ValueError("the client needs %d options and a subnegotiation buffer of 2" % SLOTS)
        t.role = core.ROLE_CLIENT

    def negotiate(self):
        """Send the offer once: WILL for each option registered for our side that carries a
        value (NAWS, TTYPE, TSPEED, XDISPLOC, NEW-ENVIRON, LINEMODE, LFLOW, COM-PORT), then
        DO SGA; one send and a flush."""
        rc = core.ERR
        t = self.t
        if not t.ended:
            pairs = []
            for code in _VALUES:
                slot = t._find(code)
                if slot is not None and (slot.policy & core.POLICY_LOCAL) != 0 and \
                        (slot.us & core.Q_STATE) == core.Q_NO:
                    pairs += [op.CMD_WILL, code]
            sga = t._find(op.OPT_SGA)
            if sga is not None and (sga.him & core.Q_STATE) == core.Q_NO:
                pairs += [op.CMD_DO, op.OPT_SGA]
            rc = t._offer(pairs) if len(pairs) > 0 else core.OK
        return rc

    def local_echo(self):
        """Whether the client echoes what is typed: while the server's ECHO is off."""
        return not self.t.remote_enabled(op.OPT_ECHO)

    def line_mode(self):
        """Whether the client sends whole lines: with LINEMODE on, while its MODE has EDIT;
        otherwise while the server's SGA is off."""
        if self.t.local_enabled(op.OPT_LINEMODE):
            line = (opt_linemode.mode(self.t) & op.LM_MODE_EDIT) != 0
        else:
            line = not self.t.remote_enabled(op.OPT_SGA)
        return line

    def set_window(self, width, height):
        """Set the window size NAWS reports, and send it now if our NAWS is on."""
        return opt_naws.set_window(self.t, width, height)

    def send_line(self, line):
        """Send a line and CR LF, then flush."""
        rc = core.ERR
        if self.t.write(line) == len(line) and self.t.write(_CRLF) == len(_CRLF):
            rc = self.t.flush()
        return rc

    def send_key(self, key):
        """Send one key, then flush: with LINEMODE's TRAPSIG a trapped character as its
        command (and DO TIMING-MARK for FLUSHOUT); any other key as data. ERR for a key
        outside 0..255."""
        rc = core.ERR
        if 0 <= key <= 0xFF:
            cmd, flags = opt_linemode.trap(self.t, key)
            if cmd != 0:
                rc = self.t.send_command(cmd)
                if rc == core.OK and (flags & op.SLC_FLUSHOUT) != 0:
                    rc = self.t.send_timing_mark()
            elif self.t.write(bytes((key,))) == 1:
                rc = self.t.flush()
        return rc

    def send_command(self, cmd):
        """Send a command (Telnet.send_command())."""
        return self.t.send_command(cmd)
