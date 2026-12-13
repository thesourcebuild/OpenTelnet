"""
The Python examples' event log, the twin of examples/common/example_log.c: one line per
OpenTelnet event, safe to print on a console. Text from the peer is printed with every byte
outside printable ASCII as \\xNN, so a client can't send escape sequences to the console
through it. Event lines are rate-limited: at most BURST a second, the rest counted and
reported ("(12 events not shown)") once the second is over, on the next event or at poll(),
so no flood of input, valid or not, can stall the decoder on a slow console. Runs on CPython
and MicroPython.
"""

from otelnet import core
from otelnet import opcodes as op

LINE_MAX = 160       # the longest line printed (longer text is cut, with "...")
BURST = 10           # the most event lines printed in one window; the rest are counted
WINDOW_MS = 1000     # the rate limit's window

_COMPORT_NAMES = ("SIGNATURE", "SET-BAUDRATE", "SET-DATASIZE", "SET-PARITY", "SET-STOPSIZE",
                  "SET-CONTROL", "NOTIFY-LINESTATE", "NOTIFY-MODEMSTATE", "FLOWCONTROL-SUSPEND",
                  "FLOWCONTROL-RESUME", "SET-LINESTATE-MASK", "SET-MODEMSTATE-MASK",
                  "PURGE-DATA")
_LFLOW_NAMES = ("OFF", "ON", "RESTART-ANY", "RESTART-XON")


def text(data, room=LINE_MAX):
    """Peer bytes as printable text: printable ASCII as it is, every other byte as \\xNN; cut
    with "..." past room characters."""
    out = []
    used = 0
    cut = False
    for b in data:
        one = chr(b) if 0x20 <= b < 0x7F and b != 0x5C else "\\x%02X" % b
        if used + len(one) + 3 > room:
            cut = True
            break
        out.append(one)
        used += len(one)
    return "".join(out) + ("..." if cut else "")


def describe(ev):
    """One event, as a line."""
    t = ev.type
    if t == core.EV_WINDOW:
        line = "window %dx%d" % (ev.window_width, ev.window_height)
    elif t == core.EV_TTYPE:
        line = "terminal type " + text(ev.text)
    elif t == core.EV_XDISPLOC:
        line = "X display " + text(ev.text)
    elif t == core.EV_CHARSET:
        line = "character set " + text(ev.text) if ev.text else \
            "character set: our request was refused"
    elif t == core.EV_TSPEED:
        line = "terminal speed %d,%d" % (ev.tspeed_tx, ev.tspeed_rx)
    elif t == core.EV_ENVIRON:
        line = "%s %s " % (op.option_name(ev.env_option),
                           "INFO" if ev.env_cmd == op.SB_INFO else "IS")
        if ev.env_count == 0:
            line += "(no variables)"
        else:
            line += ("USERVAR " if ev.env_kind == op.ENV_USERVAR else "VAR ") + text(ev.env_name)
            line += ("=" + text(ev.env_value)) if ev.env_has_value else " (undefined)"
    elif t == core.EV_COMMAND:
        line = "command " + op.command_name(ev.command)
    elif t == core.EV_OPTION:
        line = "%s (%s side) %s" % (op.option_name(ev.option_code),
                                     "our" if ev.option_local else "the peer's",
                                     "on" if ev.option_on else
                                     ("refused" if ev.option_refused else "off"))
    elif t == core.EV_COMPORT:
        if ev.comport_command == op.CPC_SIGNATURE:
            line = "COM-PORT signature " + text(ev.comport_text)
        else:
            name = _COMPORT_NAMES[ev.comport_command] \
                if ev.comport_command < len(_COMPORT_NAMES) else "?"
            line = "COM-PORT %s %d%s" % (name, ev.comport_value,
                                         " (query)" if ev.comport_query else "")
    elif t == core.EV_LINEMODE:
        if ev.linemode_what == op.LM_MODE:
            m = ev.linemode_mode
            line = "line mode: MODE" + (" EDIT" if m & op.LM_MODE_EDIT else "") + \
                (" TRAPSIG" if m & op.LM_MODE_TRAPSIG else "") + \
                (" SOFT_TAB" if m & op.LM_MODE_SOFT_TAB else "") + \
                (" LIT_ECHO" if m & op.LM_MODE_LIT_ECHO else "")
        elif ev.linemode_what == op.LM_SLC:
            line = "line mode: %s = 0x%02X (level %d)" % (
                op.slc_name(ev.linemode_function), ev.linemode_value,
                ev.linemode_flags & op.SLC_LEVELBITS)
        else:
            line = "line mode: forward mask " + ("on" if ev.linemode_forward else "off")
    elif t == core.EV_LFLOW:
        line = "flow control " + (_LFLOW_NAMES[ev.lflow_mode] if ev.lflow_mode < 4 else "?")
    elif t == core.EV_EOR:
        line = "end of record"
    elif t == core.EV_TIMING_MARK:
        line = "timing mark answered " + ("WILL" if ev.timing_mark_will else "WONT")
    elif t == core.EV_STATUS:
        line = "status: nothing on" if ev.status_count == 0 else "status %d/%d: %s %s" % (
            ev.status_index + 1, ev.status_count, op.command_name(ev.status_verb),
            op.option_name(ev.status_option))
    elif t == core.EV_SB:
        line = "subnegotiation of option %d, %d bytes" % (ev.sb_option, len(ev.sb_data))
    elif t == core.EV_WARNING:
        line = "warning " + core.warning_name(ev.warning_code)
        if ev.warning_has_option:
            line += ", option " + op.option_name(ev.warning_option)
    else:
        line = "event %d" % t
    return line


def _difference(later, earlier):
    return later - earlier


class Log:
    """The log of one connection: print_fn(line) shows a line, now_ms() is the clock and
    diff_ms(later, earlier) the time between two of its readings (MicroPython:
    time.ticks_ms and time.ticks_diff, whose count wraps), prefix ("[2] ", ...) goes before
    each line."""

    def __init__(self, print_fn, now_ms, prefix="", diff_ms=_difference):
        self._print = print_fn
        self._now_ms = now_ms
        self._diff_ms = diff_ms
        self._prefix = prefix
        self._started = False
        self._window_ms = 0
        self._lines = 0
        self._skipped = 0

    def line(self, line):
        """A line of the example's own."""
        self._print(self._prefix + line)

    def event(self, ev):
        """One event, when the rate allows (else it is counted)."""
        self._window()
        if self._lines < BURST:
            self._lines += 1
            self._print(self._prefix + describe(ev))
        else:
            self._skipped += 1

    def poll(self):
        """Report the events not shown once their window is over; call it from time to time
        (the examples' poll() does), so a count isn't lost when a flood stops."""
        self._window()

    def _window(self):
        now = self._now_ms()
        if not self._started or self._diff_ms(now, self._window_ms) >= WINDOW_MS:
            if self._skipped > 0:
                self._print(self._prefix + "(%d events not shown)" % self._skipped)
                self._skipped = 0
            self._started = True
            self._window_ms = now
            self._lines = 0
