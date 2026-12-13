"""
The Python example servers' session, the twin of examples/common/example_session.c: a line
echo over one connection, with every option OpenTelnet implements.

The session offers ECHO, SGA and NAWS (the server role), then asks for TTYPE, TSPEED,
XDISPLOC, NEW-ENVIRON (the old ENVIRON when NEW-ENVIRON is refused), LINEMODE, LFLOW and
CHARSET; a client that offers COM-PORT gets a port that remembers its settings, and BINARY is
accepted both ways. Each line typed is answered; "info" shows what the client's terminal told
the server, "quit" ends the session. Every event is logged (example_log.py). While LINEMODE's
EDIT is on the client edits and echoes each line itself, so the server stops echoing.
Terminal types are asked for until a name repeats or after TTYPES names. Runs on CPython and
MicroPython.
"""

from example_log import Log, text
from otelnet import core
from otelnet import opcodes as op
from otelnet import server as server_mod
from otelnet import opt_binary, opt_charset, opt_comport, opt_environ, opt_lflow
from otelnet import opt_linemode, opt_tspeed, opt_ttype, opt_xdisploc

RX_SIZE = 256
SB_SIZE = 256     # an environment list, LINEMODE's SLC table
SLOTS = 16        # the server's 5 and the session's 10
TTYPES = 16       # the most terminal types asked for
ENV_MAX = 8       # the environment variables kept
LINE_MAX = 80     # the longest line typed

GREETING = (b"OpenTelnet example server.\r\n"
            b"Type a line: 'info' shows what your terminal told the server, 'quit' ends.\r\n")


class ComPort:
    """The COM-PORT access server's side: each request applied to a port and answered with
    the setting it now uses (the twin of examples/common/example_comport.c). apply(settings)
    takes a dict of baud, datasize, parity, stopsize, flow, dtr, rts, brk and returns False
    when the port can't; it is called only when something changed. The example servers' port
    only remembers its settings."""

    def __init__(self, apply=None, purge=None, signature=b"OpenTelnet example server"):
        self.now = {"baud": 9600, "datasize": 8, "parity": op.CPC_PARITY_NONE,
                    "stopsize": op.CPC_STOPSIZE_1, "flow": op.CPC_CONTROL_FLOW_NONE,
                    "dtr": True, "rts": True, "brk": False}
        self._apply = apply
        self._purge = purge
        self.signature = signature
        self.suspended = False  # the client asked us to stop sending (FLOWCONTROL-SUSPEND)

    def _set(self, key, value):
        if self.now[key] != value:
            want = dict(self.now)
            want[key] = value
            if self._apply is None or self._apply(want):
                self.now = want

    def event(self, t, ev):
        """Apply an EV_COMPORT event and answer it (from the connection's handler)."""
        cmd = ev.comport_command
        value = ev.comport_value
        answer = None
        keys = {op.CPC_SET_BAUDRATE: "baud", op.CPC_SET_DATASIZE: "datasize",
                op.CPC_SET_PARITY: "parity", op.CPC_SET_STOPSIZE: "stopsize"}
        if cmd in keys:
            if not ev.comport_query:
                self._set(keys[cmd], value)
            answer = self.now[keys[cmd]]
        elif cmd == op.CPC_SET_CONTROL:
            answer = self._control(value)
        elif cmd in (op.CPC_SET_LINESTATE_MASK, op.CPC_SET_MODEMSTATE_MASK):
            answer = value  # confirming it makes it the mask notify() applies
        elif cmd == op.CPC_PURGE_DATA:
            if self._purge is not None:
                self._purge(value)
            answer = value
        elif cmd == op.CPC_FLOWCONTROL_SUSPEND:
            self.suspended = True
        elif cmd == op.CPC_FLOWCONTROL_RESUME:
            self.suspended = False
        elif cmd == op.CPC_SIGNATURE and not ev.comport_text and self.signature:
            opt_comport.signature(t, self.signature)  # an empty one asks for ours
        if answer is not None:
            opt_comport.confirm(t, cmd, answer)

    def _control(self, value):
        """SET-CONTROL: flow control, break, DTR, RTS; the answer is the setting in use in the
        group value belongs to."""
        flows = {op.CPC_CONTROL_FLOW_NONE: op.CPC_CONTROL_FLOW_NONE,
                 op.CPC_CONTROL_FLOW_XONXOFF: op.CPC_CONTROL_FLOW_XONXOFF,
                 op.CPC_CONTROL_FLOW_HARDWARE: op.CPC_CONTROL_FLOW_HARDWARE,
                 op.CPC_CONTROL_INFLOW_NONE: op.CPC_CONTROL_FLOW_NONE,
                 op.CPC_CONTROL_INFLOW_XONXOFF: op.CPC_CONTROL_FLOW_XONXOFF,
                 op.CPC_CONTROL_INFLOW_HARDWARE: op.CPC_CONTROL_FLOW_HARDWARE}
        if value in flows:
            self._set("flow", flows[value])
        elif value in (op.CPC_CONTROL_BREAK_ON, op.CPC_CONTROL_BREAK_OFF):
            self._set("brk", value == op.CPC_CONTROL_BREAK_ON)
        elif value in (op.CPC_CONTROL_DTR_ON, op.CPC_CONTROL_DTR_OFF):
            self._set("dtr", value == op.CPC_CONTROL_DTR_ON)
        elif value in (op.CPC_CONTROL_RTS_ON, op.CPC_CONTROL_RTS_OFF):
            self._set("rts", value == op.CPC_CONTROL_RTS_ON)
        n = self.now
        if value <= op.CPC_CONTROL_FLOW_HARDWARE or value in (op.CPC_CONTROL_FLOW_DCD,
                                                              op.CPC_CONTROL_FLOW_DSR):
            answer = n["flow"]
        elif value <= op.CPC_CONTROL_BREAK_OFF:
            answer = op.CPC_CONTROL_BREAK_ON if n["brk"] else op.CPC_CONTROL_BREAK_OFF
        elif value <= op.CPC_CONTROL_DTR_OFF:
            answer = op.CPC_CONTROL_DTR_ON if n["dtr"] else op.CPC_CONTROL_DTR_OFF
        elif value <= op.CPC_CONTROL_RTS_OFF:
            answer = op.CPC_CONTROL_RTS_ON if n["rts"] else op.CPC_CONTROL_RTS_OFF
        elif n["flow"] == op.CPC_CONTROL_FLOW_XONXOFF:
            answer = op.CPC_CONTROL_INFLOW_XONXOFF
        elif n["flow"] == op.CPC_CONTROL_FLOW_HARDWARE:
            answer = op.CPC_CONTROL_INFLOW_HARDWARE
        else:
            answer = op.CPC_CONTROL_INFLOW_NONE
        return answer


class Session:
    """One session over one connection: recv and send are the port connection's I/O,
    print_fn, now_ms, diff_ms and prefix the log's (example_log.Log)."""

    def __init__(self, recv, send, print_fn, now_ms, prefix="", diff_ms=None, flush=None):
        if diff_ms is None:
            self.log = Log(print_fn, now_ms, prefix)
        else:
            self.log = Log(print_fn, now_ms, prefix, diff_ms)
        self.srv = server_mod.Server(recv, send, flush, RX_SIZE, SB_SIZE, SLOTS)
        self.comport = ComPort()
        self.width = 0
        self.height = 0
        self.ttype = ""
        self.last_ttype = ""
        self.ttypes = 0
        self.speed = None
        self.display = ""
        self.charset = ""
        self.env = []  # [user, name, value or None]
        self.line = bytearray()
        self.after_cr = False
        self.over = False

    def start(self):
        """Every option, the offer and the requests, and the greeting. OK or ERR."""
        t = self.srv.t
        both = core.POLICY_LOCAL | core.POLICY_REMOTE
        remote = core.POLICY_REMOTE
        self.srv.map_ec_el(0x08, 0x15)  # the line editor's own keys for EC and EL
        ok = t.use(opt_binary.option, None, both) == core.OK and \
            t.use(opt_ttype.option, None, remote) == core.OK and \
            t.use(opt_tspeed.option, None, remote) == core.OK and \
            t.use(opt_xdisploc.option, None, remote) == core.OK and \
            t.use(opt_environ.new_option, None, remote) == core.OK and \
            t.use(opt_environ.old_option, opt_environ.State(), remote) == core.OK and \
            t.use(opt_linemode.option, opt_linemode.State(op.LM_MODE_EDIT | op.LM_MODE_TRAPSIG),
                  remote) == core.OK and \
            t.use(opt_lflow.option, opt_lflow.State(), remote) == core.OK and \
            t.use(opt_charset.option, opt_charset.State((b"UTF-8", b"US-ASCII")),
                  both) == core.OK and \
            t.use(opt_comport.option, opt_comport.State(), remote) == core.OK
        t.set_handler(self._on_event)
        # The offer, then what the server would like to know; COM-PORT waits for the client's
        # WILL (RFC 2217)
        ok = ok and self.srv.negotiate() == core.OK
        for opt in (op.OPT_TTYPE, op.OPT_TSPEED, op.OPT_XDISPLOC, op.OPT_NEW_ENVIRON,
                    op.OPT_LINEMODE, op.OPT_LFLOW):
            ok = ok and t.request_remote(opt, True) == core.OK
        ok = ok and t.request_local(op.OPT_CHARSET, True) == core.OK
        if ok:
            self._say(GREETING + b"> ")
            ok = not self.over and t.flush() == core.OK
        return core.OK if ok else core.ERR

    def poll(self):
        """Read what the client has sent and answer it. OK while the session goes on, ERR when
        the client has gone or typed quit (then close the connection)."""
        rc = core.ERR
        if not self.over:
            t = self.srv.t
            self.log.poll()
            a = t.available()
            while a == 1 and not self.over:
                self._key(t.read())
                if not self.over:
                    a = t.available()
            if not self.over and t.flush() != core.OK:
                self.over = True
            rc = core.OK if a >= 0 and not self.over else core.ERR
        return rc

    # Events (the connection's handler)

    def _on_event(self, t, ev):
        self.log.event(ev)
        e = ev.type
        if e == core.EV_WINDOW:
            self.width = ev.window_width
            self.height = ev.window_height
        elif e == core.EV_TTYPE:
            self._ttype(t, text(ev.text, 48))
        elif e == core.EV_TSPEED:
            self.speed = (ev.tspeed_tx, ev.tspeed_rx)
        elif e == core.EV_XDISPLOC:
            self.display = text(ev.text, 48)
        elif e == core.EV_CHARSET:
            self.charset = text(ev.text, 48)
        elif e == core.EV_ENVIRON:
            self._env(ev)
        elif e == core.EV_OPTION:
            self._option(t, ev)
        elif e == core.EV_LINEMODE and ev.linemode_what == op.LM_MODE:
            # With EDIT the client edits and echoes each line itself
            self._echo(t, (ev.linemode_mode & op.LM_MODE_EDIT) == 0)
        elif e == core.EV_COMMAND:
            self._command(ev.command)
        elif e == core.EV_COMPORT:
            self.comport.event(t, ev)

    def _ttype(self, t, name):
        # RFC 1091: the last name sent twice ends the list; a client that starts again from
        # the top sends the first one again
        more = self.ttypes == 0 or (name != self.last_ttype and name != self.ttype)
        if self.ttypes == 0:
            self.ttype = name
        self.last_ttype = name
        self.ttypes += 1
        if more and self.ttypes < TTYPES:
            opt_ttype.request(t)

    def _env(self, ev):
        if ev.env_cmd == op.SB_IS and ev.env_index == 0:
            self.env = []
        if ev.env_count > 0:
            user = ev.env_kind == op.ENV_USERVAR
            name = text(ev.env_name, 48)
            value = text(ev.env_value, 48) if ev.env_has_value else None
            found = False
            for entry in self.env:
                if entry[0] == user and entry[1] == name:
                    entry[2] = value
                    found = True
            if not found and len(self.env) < ENV_MAX:
                self.env.append([user, name, value])

    def _option(self, t, ev):
        code = ev.option_code
        if code == op.OPT_NEW_ENVIRON and not ev.option_local and ev.option_refused:
            # An older client: the old ENVIRON (RFC 1408, with RFC 1571's rules)
            t.request_remote(op.OPT_ENVIRON, True)
        elif code == op.OPT_CHARSET and ev.option_local and ev.option_on:
            opt_charset.request(t)
        elif code == op.OPT_LINEMODE and not ev.option_local and not ev.option_on:
            self._echo(t, True)  # no more local editing

    def _command(self, cmd):
        if cmd in (op.CMD_IP, op.CMD_ABORT):
            self.line = bytearray()
            self._say(b"^C\r\n> ")
        elif cmd == op.CMD_EOF and len(self.line) == 0:
            self._say(b"Bye.\r\n")
            self.over = True

    def _echo(self, t, on):
        if t.local_enabled(op.OPT_ECHO) != on:
            t.request_local(op.OPT_ECHO, on)

    # The line editor

    def _key(self, b):
        echo = self.srv.t.local_enabled(op.OPT_ECHO)
        after_cr = self.after_cr
        self.after_cr = b == 0x0D
        if after_cr and b in (0x0A, 0x00):
            pass  # the rest of CR LF
        elif b in (0x0D, 0x0A):
            if echo:
                self._say(b"\r\n")
            self._line()
        elif b in (0x08, 0x7F):
            self._erase(echo)
        elif b == 0x15:
            while self.line:
                self._erase(echo)
        elif b == 0x03:
            self._command(op.CMD_IP)
        elif b == 0x04:
            self._command(op.CMD_EOF)
        elif b >= 0x20 and len(self.line) < LINE_MAX:
            self.line.append(b)
            if echo:
                self._say(bytes((b,)))

    def _erase(self, echo):
        if self.line:
            self.line.pop()
            while self.line and (self.line[-1] & 0xC0) == 0x80:
                self.line.pop()  # the rest of a UTF-8 character
            if echo:
                self._say(b"\b \b")

    def _line(self):
        line = bytes(self.line)
        self.line = bytearray()
        if line == b"quit":
            self._say(b"Bye.\r\n")
            self.over = True
        elif line == b"info":
            self._info()
            self._say(b"> ")
        elif line:
            self._say(b"You typed: " + line + b"\r\n> ")
        else:
            self._say(b"> ")

    def _info(self):
        t = self.srv.t
        lines = [
            "Window:         " + ("%dx%d" % (self.width, self.height)
                                  if self.width or self.height else "unknown"),
            "Terminal type:  %s (%d sent)" % (self.ttype or "unknown", self.ttypes),
            "Terminal speed: " + ("%d,%d" % self.speed if self.speed else "unknown"),
            "X display:      " + (self.display or "unknown"),
            "Character set:  " + (self.charset or "not agreed"),
            "Line mode:      " + ("off" if not t.remote_enabled(op.OPT_LINEMODE) else
                                  ("on, EDIT" if opt_linemode.mode(t) & op.LM_MODE_EDIT else "on")),
            "Binary:         %s, %s" % (
                "from you" if t.remote_enabled(op.OPT_BINARY) else "not from you",
                "to you" if t.local_enabled(op.OPT_BINARY) else "not to you"),
            "Environment:    %d variables" % len(self.env),
        ]
        for user, name, value in self.env:
            lines.append("  " + ("(user) " if user else "") + name +
                         ("=" + value if value is not None else " (undefined)"))
        self._say(("\r\n".join(lines) + "\r\n").encode())

    def _say(self, data):
        """Send to the client; a failed send ends the session."""
        if not self.over and self.srv.t.write(data) < 0:
            self.over = True
