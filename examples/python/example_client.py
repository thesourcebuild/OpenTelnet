"""
The Python example clients' session, the twin of examples/common/example_client.c: a terminal
on a console, over one connection.

What the server sends goes to the console; what is typed goes to the server, a key at a time,
or a line at a time while the client is in line mode (the server's SGA off, or LINEMODE with
EDIT): the line is then edited here and echoed here while the server doesn't echo. The client
offers its window size, terminal type, speed, USER, LINEMODE, LFLOW, CHARSET and BINARY, and
COM-PORT when asked to. Ctrl-] opens the telnet> prompt ("help" lists its commands). Runs on
CPython and MicroPython.
"""

from example_log import Log
from otelnet import client as client_mod
from otelnet import core
from otelnet import opcodes as op
from otelnet import opt_binary, opt_charset, opt_comport, opt_environ, opt_lflow
from otelnet import opt_linemode, opt_naws, opt_status, opt_tspeed, opt_ttype

RX_SIZE = 256
SB_SIZE = 256
SLOTS = 16
LINE_MAX = 128
COMMAND_MAX = 48
ESCAPE = 0x1D  # Ctrl-]: the command prompt

_COMMANDS = {"ayt": op.CMD_AYT, "ip": op.CMD_IP, "brk": op.CMD_BRK, "ao": op.CMD_AO,
             "eof": op.CMD_EOF, "susp": op.CMD_SUSP, "abort": op.CMD_ABORT, "nop": op.CMD_NOP,
             "ec": op.CMD_EC, "el": op.CMD_EL}

# A COM-PORT setting by name: its command, the value that asks for it, and its words' values
_SETTINGS = {
    "parity": (op.CPC_SET_PARITY, 0, {"none": 1, "odd": 2, "even": 3, "mark": 4, "space": 5}),
    "stop": (op.CPC_SET_STOPSIZE, 0, {"1": 1, "2": 2, "1.5": 3}),
    "flow": (op.CPC_SET_CONTROL, 0, {"none": 1, "xon": 2, "hw": 3}),
    "break": (op.CPC_SET_CONTROL, 4, {"on": 5, "off": 6}),
    "dtr": (op.CPC_SET_CONTROL, 7, {"on": 8, "off": 9}),
    "rts": (op.CPC_SET_CONTROL, 10, {"on": 11, "off": 12}),
    "purge": (op.CPC_PURGE_DATA, None, {"in": 1, "out": 2, "both": 3}),
}

HELP = (b"Commands: ayt ip brk ao eof susp abort nop ec el | tm | status | quit\r\n"
        b"COM-PORT: baud [n] | data [n] | parity [none|odd|even|mark|space] | stop [1|2|1.5]\r\n"
        b"          flow [none|xon|hw] | break|dtr|rts [on|off] | purge in|out|both | signature\r\n"
        b"An empty line goes back to the session.\r\n")

_SHOWN = (core.EV_TIMING_MARK, core.EV_STATUS, core.EV_COMPORT, core.EV_LFLOW)


class Client:
    """One client session: recv and send are the port connection's I/O; read_key() returns
    a key typed or -1 (never waits), write(data) shows bytes on the console; now_ms and
    diff_ms are the clock (see example_log.Log)."""

    def __init__(self, recv, send, read_key, write, now_ms, diff_ms=None, flush=None):
        self.cli = client_mod.Client(recv, send, flush, RX_SIZE, SB_SIZE, SLOTS)
        self._read_key = read_key
        self._write = write
        if diff_ms is None:
            self._log = Log(self._print, now_ms)
        else:
            self._log = Log(self._print, now_ms, "", diff_ms)
        self.verbose = False
        self.line = bytearray()
        self.after_cr = False
        self.commanding = False
        self.command = bytearray()
        self.over = False

    def start(self, term=b"UNKNOWN", user=None, width=0, height=0, speed=0, comport=False,
              verbose=False, sb_while_asked=False):
        """The options asked for and the offer. OK or ERR. sb_while_asked: take a
        subnegotiation for an option offered but not yet agreed (set_sb_while_asked()), for
        servers that send SEND without answering our WILL, such as telnetlib3's."""
        t = self.cli.t
        both = core.POLICY_LOCAL | core.POLICY_REMOTE
        local = core.POLICY_LOCAL
        self.verbose = verbose
        env = [opt_environ.Var(op.ENV_VAR, b"USER", user)] if user else []
        ok = t.use(opt_binary.option, None, both) == core.OK and \
            t.use(opt_ttype.option, opt_ttype.State((term,)), local) == core.OK and \
            t.use(opt_environ.new_option, opt_environ.State(env), local) == core.OK and \
            t.use(opt_linemode.option, opt_linemode.State(), local) == core.OK and \
            t.use(opt_lflow.option, opt_lflow.State(), local) == core.OK and \
            t.use(opt_charset.option, opt_charset.State((b"UTF-8",)), both) == core.OK
        if ok and width:
            ok = t.use(opt_naws.option, opt_naws.State(), local) == core.OK and \
                self.cli.set_window(width, height) == core.OK
        if ok and speed:
            ok = t.use(opt_tspeed.option, opt_tspeed.State(speed, speed), local) == core.OK
        if ok and comport:
            ok = t.use(opt_comport.option, None, local) == core.OK
        t.set_sb_while_asked(sb_while_asked)
        t.set_handler(self._on_event)
        ok = ok and self.cli.negotiate() == core.OK
        return core.OK if ok else core.ERR

    def set_window(self, width, height):
        """The console's window changed: tell the server (NAWS)."""
        if not self.over and self.cli.set_window(width, height) != core.OK and \
                self.cli.t.remote_enabled(op.OPT_NAWS):
            self.over = True

    def poll(self):
        """Show what the server sent, send what was typed. OK while the session goes on, ERR
        when the server has gone or quit was typed (then close the connection)."""
        rc = core.ERR
        if not self.over:
            self._log.poll()
            self._output()
            k = self._read_key() if not self.over else -1
            while k >= 0 and not self.over:
                self._key(k)
                k = self._read_key() if not self.over else -1
            rc = core.ERR if self.over else core.OK
        return rc

    # Events and output

    def _on_event(self, t, ev):
        if self.verbose or ev.type in _SHOWN:
            self._log.event(ev)

    def _print(self, line):
        self._write(b"\r\n[" + line.encode() + b"]\r\n")

    def _output(self):
        t = self.cli.t
        buf = bytearray(128)
        n = t.read_into(buf)
        while n > 0 or (n == 0 and t.pending()):
            if n > 0:
                self._write(bytes(buf[:n]))
            n = t.read_into(buf)
        if n < 0:
            self._write(b"\r\n[Connection closed]\r\n")
            self.over = True

    # Keys

    def _key(self, k):
        if self.commanding:
            self._command_key(k)
        elif k == ESCAPE:
            self.commanding = True
            self.command = bytearray()
            self._write(b"\r\ntelnet> ")
        elif self.cli.line_mode():
            self._line_key(k)
        elif self.cli.send_key(k) != core.OK:
            self.over = True
        elif self.cli.local_echo():
            if k == 0x0D:
                self._write(b"\r\n")
            elif k >= 0x20 and k != 0x7F:
                self._write(bytes((k,)))

    def _line_key(self, k):
        t = self.cli.t
        echo = self.cli.local_echo()
        after_cr = self.after_cr
        self.after_cr = k == 0x0D
        if after_cr and k == 0x0A:
            pass  # the rest of CR LF
        elif opt_linemode.trap(t, k)[0] != 0:
            # LINEMODE's TRAPSIG: the key goes as its command, and the line is dropped
            self.line = bytearray()
            if self.cli.send_key(k) != core.OK:
                self.over = True
            if echo:
                self._write(b"\r\n")
        elif k in (0x0D, 0x0A):
            if echo:
                self._write(b"\r\n")
            if self.cli.send_line(bytes(self.line)) != core.OK:
                self.over = True
            self.line = bytearray()
        elif k in (0x08, 0x7F):
            if self.line:
                self.line.pop()
                while self.line and (self.line[-1] & 0xC0) == 0x80:
                    self.line.pop()
                if echo:
                    self._write(b"\b \b")
        elif k == 0x15:
            if echo:
                self._write(b"\b \b" * len(self.line))
            self.line = bytearray()
        elif opt_linemode.forwards(t, k):
            # A forward character: what is typed so far goes now, without a line end
            if t.write(bytes(self.line) + bytes((k,))) < 0 or t.flush() != core.OK:
                self.over = True
            self.line = bytearray()
        elif (k >= 0x20 or k == 0x09) and len(self.line) < LINE_MAX:
            self.line.append(k)
            if echo:
                self._write(bytes((k,)))
        elif k < 0x20 and self.cli.send_key(k) != core.OK:
            self.over = True  # a control key the line editor doesn't take: sent as it is

    # The telnet> prompt

    def _command_key(self, k):
        if k in (0x0D, 0x0A):
            self._write(b"\r\n")
            self.commanding = False
            self._run(bytes(self.command).decode())
        elif k in (0x08, 0x7F):
            if self.command:
                self.command.pop()
                self._write(b"\b \b")
        elif k in (0x03, ESCAPE):
            self.commanding = False
            self._write(b"\r\n")
        elif 0x20 <= k < 0x7F and len(self.command) < COMMAND_MAX:
            self.command.append(k)
            self._write(bytes((k,)))

    def _run(self, text):
        t = self.cli.t
        parts = text.split(" ", 1)
        word = parts[0]
        arg = parts[1] if len(parts) > 1 else ""
        rc = core.OK
        if word in _COMMANDS:
            rc = self.cli.send_command(_COMMANDS[word])
        elif word == "":
            pass  # back to the session
        elif word in ("quit", "close"):
            self.over = True
        elif word in ("help", "?"):
            self._write(HELP)
        elif word == "tm":
            rc = t.send_timing_mark()
        elif word == "status":
            if t.remote_enabled(op.OPT_STATUS):
                rc = opt_status.request(t)
            else:
                # The answer comes once the server agrees (DO STATUS); then ask again
                rc = t.request_remote(op.OPT_STATUS, True)
                self._write(b"STATUS asked for: try again once the server agrees.\r\n")
        else:
            rc = self._setting(word, arg)
            if rc == core.ERR and not t.local_enabled(op.OPT_COM_PORT):
                self._write(b"Unknown command, or COM-PORT is off (help lists the commands).\r\n")
                rc = core.OK
        if rc != core.OK:
            self._write(b"Not sent.\r\n")

    def _setting(self, word, arg):
        """A COM-PORT setting; without a value, the current one is asked for. OK or ERR."""
        t = self.cli.t
        rc = core.ERR
        if word == "signature":
            rc = opt_comport.signature(t)
        elif word in ("baud", "data"):
            if arg == "" or arg.isdigit():
                rc = opt_comport.send(t, op.CPC_SET_BAUDRATE if word == "baud" else
                                      op.CPC_SET_DATASIZE, int(arg) if arg else 0)
        elif word in _SETTINGS:
            command, ask, words = _SETTINGS[word]
            value = words.get(arg) if arg else ask
            if value is not None:
                rc = opt_comport.send(t, command, value)
        return rc
