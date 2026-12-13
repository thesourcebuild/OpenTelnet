"""
The Telnet protocol engine: one connection's decoder, RFC 1143 negotiation, subnegotiation
framing and output. The Python twin of src/otelnet_core.c, with the same behaviour and the
same rules (see otelnet_core.h); it runs on CPython and MicroPython alike (no annotations:
core.pyi has the types).

The port gives each connection its I/O as three callables:

- ``recv(max)``: up to max received bytes without waiting; ``b""`` when none is waiting,
  ``None`` when the connection is gone (closed, reset, failed);
- ``send(data)``: send all of data, giving up after the port's send deadline; True, or False
  on failure. Called with up to MSG_BUF bytes of gathered output at a time, or with a long
  stretch of the application's data straight from write();
- ``flush()`` (optional): push out what send queued; True, or False on failure.

Reading is lazy: available() decodes only up to the next data byte, read() takes it, and
read_into() copies many, stopping before a control sequence (it handles the ones waiting at
the front first). One handler per connection (set_handler(fn), called as fn(t, ev)) gets
every event, in stream order, from inside the decoding calls. It must not call available(),
read(), read_into() or init(): the first three return ERR there.

Functions return OK, ERR or a count, and raise no exception for a refused call. Buffers are
bytearrays of the sizes given at construction, so a peer can't make them grow. No recursion.
"""

from otelnet import opcodes as op

OK = 0
ERR = -1

# Option policies (use())
POLICY_LOCAL = 0x01     # we accept the peer's DO: our side may turn on
POLICY_REMOTE = 0x02    # we accept the peer's WILL: its side may turn on
POLICY_ONE_SHOT = 0x04  # never on: every DO is answered (TIMING-MARK, and only it)

# Connection roles
ROLE_NONE = 0
ROLE_SERVER = 1
ROLE_CLIENT = 2

SB_GIVE_UP_DEFAULT = 1024

# The connection's output buffer: each message, and each write(), goes to send in pieces of
# this size, the rest at its end (OTELNET_MSG_BUF)
MSG_BUF = 128

# The most requests one offer may hold (the client's longest has nine: eight WILLs and DO SGA)
OFFER_MAX = 16

# Event types (the same numbers as otelnet_event_type_t)
EV_NONE = 0
EV_WINDOW = 1
EV_TTYPE = 2
EV_XDISPLOC = 3
EV_CHARSET = 4
EV_TSPEED = 5
EV_ENVIRON = 6
EV_COMMAND = 7
EV_OPTION = 8
EV_COMPORT = 9
EV_LINEMODE = 10
EV_LFLOW = 11
EV_EOR = 12
EV_TIMING_MARK = 13
EV_STATUS = 14
EV_SB = 15
EV_WARNING = 16

# Warning codes (the same numbers as otelnet_warning_t)
WARN_NONE = 0
WARN_NEGOTIATION = 1
WARN_SB_TOO_LONG = 2
WARN_SB_GIVEN_UP = 3
WARN_SB_CUT = 4
WARN_SB_NOT_ON = 5
WARN_SB_MALFORMED = 6
WARN_UNKNOWN_COMMAND = 7
WARN_OUT_OF_TURN = 8

_WARNING_NAMES = (
    op.UNASSIGNED, "NEGOTIATION", "SB_TOO_LONG", "SB_GIVEN_UP", "SB_CUT",
    "SB_NOT_ON", "SB_MALFORMED", "UNKNOWN_COMMAND", "OUT_OF_TURN",
)

# RFC 1143 states, kept in a slot's us and him
Q_NO = 0
Q_YES = 1
Q_WANTNO = 2
Q_WANTYES = 3
Q_STATE = 0x0F
Q_STARTED = 0x20   # the option's code was last told "on" (its on_change)
Q_REPORTED = 0x40  # the handler was last told "on"
Q_OPPOSITE = 0x80

# Parser states
_ST_DATA = 0
_ST_IAC = 1
_ST_VERB = 2
_ST_SB = 3
_ST_SB_IAC = 4
_ST_CR = 5      # CR received with text input on: LF or NUL may follow

_IAC_IAC = bytes((op.CMD_IAC, op.CMD_IAC))
_CR_NUL = bytes((op.NVT_CR, op.NVT_NUL))
_CR_LF = bytes((op.NVT_CR, op.NVT_LF))

_SENDABLE = (
    op.CMD_NOP, op.CMD_BRK, op.CMD_IP, op.CMD_AO, op.CMD_AYT, op.CMD_EC, op.CMD_EL,
    op.CMD_EOF, op.CMD_SUSP, op.CMD_ABORT,
)


def warning_name(code):
    """A warning code's name ("SB_TOO_LONG", ...), or UNASSIGNED."""
    name = op.UNASSIGNED
    if 0 <= code < len(_WARNING_NAMES):
        name = _WARNING_NAMES[code]
    return name


class Event:
    """An event: ``type``, and C's otelnet_event_t members as ``<member>_<field>``
    (``window_width``, ``env_name``, ``option_refused``); a C string's pointer and length are
    one bytes field (``text``, ``env_value``, ``status_sb``, ``sb_data``)."""

    def __init__(self, type):
        self.type = type
        self.window_width = 0
        self.window_height = 0
        self.text = b""
        self.tspeed_tx = 0
        self.tspeed_rx = 0
        self.env_option = 0
        self.env_cmd = 0
        self.env_kind = 0
        self.env_name = b""
        self.env_has_value = False
        self.env_value = b""
        self.env_index = 0
        self.env_count = 0
        self.command = 0
        self.option_code = 0
        self.option_local = False
        self.option_on = False
        self.option_refused = False
        self.comport_command = 0
        self.comport_value = 0
        self.comport_query = False
        self.comport_text = b""
        self.linemode_what = 0
        self.linemode_mode = 0
        self.linemode_forward = False
        self.linemode_function = 0
        self.linemode_flags = 0
        self.linemode_value = 0
        self.lflow_mode = 0
        self.timing_mark_will = False
        self.status_verb = 0
        self.status_option = 0
        self.status_sb = b""
        self.status_index = 0
        self.status_count = 0
        self.sb_option = 0
        self.sb_data = b""
        self.warning_code = 0
        self.warning_option = 0
        self.warning_has_option = False


class Option:
    """An option's behaviour: OpenTelnet's own option code (otelnet.opt_*), or an
    application's own option, which has no functions (its subnegotiations are raw EV_SB
    events while it is on on either side).

    ``on_change(t, state, local, on)`` runs on the receive path when a side turns on or off.
    ``on_sb(t, state, data)`` gets a complete block's payload (after the option byte) as a
    memoryview of the subnegotiation buffer, which it may rewrite in place. ``state_needed``
    holds the POLICY_* sides that need a state: use() refuses None for them."""

    def __init__(self, code, min_sb=1, on_change=None, on_sb=None, state_needed=0):
        self.code = code
        self.min_sb = min_sb
        self.on_change = on_change
        self.on_sb = on_sb
        self.state_needed = state_needed


class _Slot:
    def __init__(self, option, state, policy):
        self.option = option
        self.state = state
        self.policy = policy
        self.us = Q_NO
        self.him = Q_NO


class Telnet:
    """One connection's protocol state."""

    def __init__(self, recv, send, flush=None, rx_size=256, sb_size=64, max_options=8):
        self._in_handler = False
        if self.init(recv, send, flush, rx_size, sb_size, max_options) != OK:
            raise ValueError("recv and send are needed, and sizes of at least 1")

    # ── Setup ────────────────────────────────────────────────────────────────

    def init(self, recv, send, flush=None, rx_size=256, sb_size=64, max_options=8):
        """Start the connection from a clean state (the buffers are made anew)."""
        rc = ERR
        if recv is not None and send is not None and rx_size > 0 and sb_size > 0 \
                and max_options >= 0:
            self._recv = recv
            self._send = send
            self._flush = flush
            self._rx = bytearray(rx_size)
            self._rx_len = 0
            self._rx_pos = 0
            self._sb = bytearray(sb_size)
            self._sb_len = 0
            self._tx = bytearray(MSG_BUF)
            self._tx_len = 0
            self._sb_count = 0
            self._sb_overflow = False
            self._max_options = max_options
            self._slots = []
            self._data = -1
            self._state = _ST_DATA
            self._verb = 0
            self._give_up = max(sb_size, SB_GIVE_UP_DEFAULT)
            self._sb_while_asked = False
            self._text_input = False
            self._received = False
            self._ayt_done = False
            self._status_done = False
            self.bin_tx = False
            self.bin_rx = False
            self._ayt = None
            self._ec_el_mapped = False
            self._ec_byte = 0
            self._el_byte = 0
            self.role = ROLE_NONE
            self._tm_outstanding = 0
            self._handler = None
            self._in_handler = False
            self.ended = False
            rc = OK
        return rc

    def use(self, option, state=None, policy=0):
        """Register an option with this connection's policy for it."""
        rc = ERR
        one_shot_ok = option is not None and \
            ((policy & POLICY_ONE_SHOT) != 0) == (option.code == op.OPT_TM)
        if one_shot_ok and not self.ended and len(self._slots) < self._max_options \
                and self._find(option.code) is None and option.min_sb <= len(self._sb) \
                and (state is not None or (policy & option.state_needed) == 0):
            self._slots.append(_Slot(option, state, policy))
            rc = OK
        return rc

    def set_handler(self, fn):
        """Set the event handler, fn(t, ev), or None. Inside the handler: from the next event."""
        self._handler = fn

    def set_sb_give_up(self, n):
        """Bound a subnegotiation that never ends (raised to the buffer size)."""
        self._give_up = max(n, len(self._sb))

    def set_sb_while_asked(self, on):
        """Take a subnegotiation for a side we have asked for but the peer hasn't agreed to
        yet, as BSD's telnet client does (otelnet_set_sb_while_asked()). Off by default."""
        self._sb_while_asked = bool(on)

    def set_text_input(self, on):
        """While the peer's BINARY is off, read CR LF as LF and CR NUL as CR, so a line ends
        in one byte (otelnet_set_text_input()). A CR is held until the byte after it comes;
        a CR followed by anything else is read as CR and that byte. Off by default: CR LF is
        read as CR LF. Turning it off while a CR is held makes that CR the data byte waiting
        for read() or read_into()."""
        self._text_input = bool(on)
        if not self._text_input and self._state == _ST_CR:
            # While one is held, no data byte is waiting (the decoder stops at one)
            self._state = _ST_DATA
            self._data = op.NVT_CR

    # ── Reading ──────────────────────────────────────────────────────────────

    def available(self):
        """Decode up to the next data byte: 1 when one is ready, 0 when not, ERR."""
        rc = ERR
        if not self._in_handler and not self.ended:
            stop = self._data >= 0
            self._begin_call()
            while not stop:
                if self._rx_pos < self._rx_len:
                    out = self._decode_next()
                    if out >= 0:
                        self._data = out
                        stop = True
                elif not self._received:
                    self._receive()
                    stop = self._rx_len == 0
                else:
                    stop = True
                stop = stop or self.ended
            if not self.ended:
                rc = 1 if self._data >= 0 else 0
        return rc

    def read(self):
        """The data byte available() found (decodes nothing), or ERR."""
        rc = ERR
        if not self._in_handler and not self.ended and self._data >= 0:
            rc = self._data
            self._data = -1
        return rc

    def read_into(self, buf):
        """Copy data bytes into buf: control sequences at the front are handled first, then
        data is copied up to the next one. The count, or ERR."""
        rc = ERR
        if not self._in_handler and not self.ended:
            n = len(buf)
            count = 0
            stop = n == 0
            self._begin_call()
            if not stop and self._data >= 0:
                buf[count] = self._data
                count += 1
                self._data = -1
            while not stop and count < n:
                if self._rx_pos < self._rx_len:
                    b = self._rx[self._rx_pos]
                    if count > 0 and self._state == _ST_DATA and b == op.CMD_IAC \
                            and not self._is_data_ahead():
                        stop = True
                    else:
                        out = self._decode_next()
                        if out >= 0:
                            buf[count] = out
                            count += 1
                elif not self._received:
                    self._receive()
                    stop = self._rx_len == 0
                else:
                    stop = True
                stop = stop or self.ended
            if not self.ended:
                rc = count
        return rc

    def pending(self):
        """Whether the next decoding call can make progress."""
        return not self.ended and (self._data >= 0 or self._rx_pos < self._rx_len)

    # ── Writing ──────────────────────────────────────────────────────────────

    def write(self, data):
        """Send data: 0xFF doubled, a CR no LF follows in this write as CR NUL (while our
        BINARY is off). Never flushes. len(data), or ERR. The output is gathered in the
        connection's buffer (MSG_BUF bytes) and sent each time it fills; a stretch of MSG_BUF
        bytes or more with nothing to escape is sent straight from data in one send, so a
        long write stays one send instead of many buffer-sized ones."""
        rc = ERR
        if not self.ended and self._tx_send(self._put_data(data)):
            rc = len(data)
        return rc

    def write_text(self, data):
        """Send text: as write(), and a LF no CR comes before in this write as CR LF, the
        Telnet end of line, BINARY or not (a terminal needs both to start a new line). A CR
        LF already in data stays as it is. Never flushes. len(data), or ERR."""
        rc = ERR
        if not self.ended:
            # The text in pieces, each up to a LF no CR comes before: the piece as data, then
            # CR LF for that LF. A piece never ends in a CR a LF follows (that LF isn't one of
            # these), so its CRs go out as they would in the whole text.
            view = memoryview(data)
            n = len(data)
            start = 0
            ok = True
            i = 0
            while i < n and ok:
                if data[i] == op.NVT_LF and (i == 0 or data[i - 1] != op.NVT_CR):
                    ok = self._put_data(view[start:i]) and self._tx_put(_CR_LF)
                    start = i + 1
                i += 1
            if ok and start < n:
                ok = self._put_data(view[start:n])
            if self._tx_send(ok):
                rc = n
        return rc

    def flush(self):
        """Push out the port's queued output."""
        rc = ERR
        if not self.ended:
            rc = OK
            if self._flush is not None and not self._flush():
                rc = ERR
        return rc

    def send_command(self, cmd):
        """Send NOP, BRK, IP, AO, AYT, EC, EL, EOF, SUSP, ABORT, or EOR while our END-OF-RECORD
        is on; ERR for any other (GA is never sent, DM has no Synch)."""
        rc = ERR
        allowed = cmd in _SENDABLE or (cmd == op.CMD_EOR and self.local_enabled(op.OPT_EOR))
        if allowed and not self.ended:
            rc = self._send_message(bytes((op.CMD_IAC, cmd)), False)
        return rc

    def send_sb(self, option, data):
        """Send IAC SB option data IAC SE, with IAC doubled; one flush. ERR for an option
        outside 0..255."""
        rc = ERR
        if not self.ended and 0 <= option <= 0xFF:
            msg = bytearray((op.CMD_IAC, op.CMD_SB))
            _put_escaped(msg, bytes((option,)))
            _put_escaped(msg, data)
            msg.append(op.CMD_IAC)
            msg.append(op.CMD_SE)
            rc = self._send_message(msg, False)
        return rc

    def end(self):
        """End the connection: no more events, every later call returns ERR until init()."""
        self.ended = True

    # ── Negotiation ──────────────────────────────────────────────────────────

    def request_local(self, opt, on):
        """Ask for our side of a registered option on or off (RFC 1143)."""
        return self._request(opt, True, on, False)

    def request_remote(self, opt, on):
        """Ask for the peer's side of a registered option on or off (RFC 1143)."""
        return self._request(opt, False, on, False)

    def local_enabled(self, opt):
        slot = self._find(opt)
        return slot is not None and (slot.us & Q_STATE) == Q_YES

    def remote_enabled(self, opt):
        slot = self._find(opt)
        return slot is not None and (slot.him & Q_STATE) == Q_YES

    def _sb_local(self, opt):
        """Whether our side of opt takes a subnegotiation received: on, or, with
        set_sb_while_asked(), asked for (WANTYES, no opposite request queued), starting an
        asked-for side for the option's code the first time (otelnet_i_sb_local()). Every
        option's direction rule on the receive path asks this, before reading its state."""
        slot = self._find(opt)
        return slot is not None and self._sb_take(slot, True)

    def _sb_remote(self, opt):
        """The same for the peer's side."""
        slot = self._find(opt)
        return slot is not None and self._sb_take(slot, False)

    def _sb_side_on(self, q):
        """Whether a side in Q state q counts as on for a subnegotiation received."""
        state = q & Q_STATE
        return state == Q_YES or (self._sb_while_asked and state == Q_WANTYES and
                                  (q & Q_OPPOSITE) == 0)

    def _sb_take(self, slot, local):
        side = slot.us if local else slot.him
        on = self._sb_side_on(side)
        if on and (side & Q_STARTED) == 0:
            # Asked for, not yet on: a side that is on was started as it turned on.
            if local:
                slot.us = side | Q_STARTED
            else:
                slot.him = side | Q_STARTED
            if slot.option.on_change is not None:
                slot.option.on_change(self, slot.state, local, True)
        return on

    def send_timing_mark(self):
        """Send DO TIMING-MARK; the answer is an EV_TIMING_MARK event."""
        rc = ERR
        if not self.ended and self._find(op.OPT_TM) is not None and self._tm_outstanding < 0xFFFF:
            rc = self._send_message(bytes((op.CMD_IAC, op.CMD_DO, op.OPT_TM)), False)
            if rc == OK:
                self._tm_outstanding += 1
        return rc

    # ── For OpenTelnet's options and roles ───────────────────────────────────

    def _find(self, code):
        found = None
        for slot in self._slots:
            if found is None and slot.option.code == code:
                found = slot
        return found

    def _emit(self, ev):
        if self._handler is not None and not self.ended:
            self._in_handler = True
            try:
                self._handler(self, ev)
            finally:
                self._in_handler = False

    def _warn(self, code, option):
        """Raise EV_WARNING about option, or about no option when it is None (BINARY's code
        is 0 too)."""
        ev = Event(EV_WARNING)
        ev.warning_code = code
        ev.warning_option = 0 if option is None else option
        ev.warning_has_option = option is not None
        self._emit(ev)

    def _send_message(self, data, decoder):
        """Send one message, in pieces of MSG_BUF bytes, and flush it. From the decoder, a
        failure ends the connection."""
        return self._end_message(not self.ended and self._tx_put(data), decoder)

    def _end_message(self, ok, decoder):
        """Send what is gathered while ok, and flush it (otelnet_i_msg_end()). From the
        decoder, a failure ends the connection."""
        ok = self._tx_send(ok)
        if ok and self._flush is not None:
            ok = self._flush()
        rc = OK if ok else ERR
        if not ok and decoder:
            self.end()
        return rc

    def _put_data(self, data):
        """Data into the output: 0xFF doubled, and while our BINARY is off a CR no LF follows
        within data as CR NUL (RFC 854). write(), write_text() and the AYT answer. False once
        a send failed."""
        view = memoryview(data)
        n = len(data)
        start = 0
        ok = True
        i = 0
        while i < n and ok:
            b = data[i]
            escaped = None
            if b == op.CMD_IAC:
                escaped = _IAC_IAC
            elif not self.bin_tx and b == op.NVT_CR and (i + 1 >= n or data[i + 1] != op.NVT_LF):
                escaped = _CR_NUL
            if escaped is not None:
                ok = self._write_run(view[start:i]) and self._tx_put(escaped)
                start = i + 1
            i += 1
        if ok and start < n:
            ok = self._write_run(view[start:n])
        return ok

    def _tx_put(self, data):
        """Gather data in the output buffer, sending it each time it fills, so a message's
        sends depend on its bytes alone. False once a send failed."""
        ok = True
        n = len(data)
        done = 0
        while ok and done < n:
            take = min(n - done, MSG_BUF - self._tx_len)
            self._tx[self._tx_len:self._tx_len + take] = data[done:done + take]
            self._tx_len += take
            done += take
            if self._tx_len == MSG_BUF:
                ok = self._tx_send(True)
        return ok

    def _write_run(self, data):
        """One stretch of write()'s data with nothing to escape in it. A short one is
        gathered in the buffer; one of MSG_BUF bytes or more is sent straight from data,
        after what is gathered. False once a send failed."""
        if len(data) >= MSG_BUF:
            ok = self._tx_send(True) and self._send(data)
        else:
            ok = self._tx_put(data)
        return ok

    def _tx_send(self, ok):
        """Send what the output buffer holds (one send) while ok, and empty it either way,
        so the next message starts clean. ok, or False when the send failed."""
        if ok and self._tx_len > 0:
            ok = self._send(memoryview(self._tx)[:self._tx_len])
        self._tx_len = 0
        return ok

    def _status_due(self):
        due = not self._status_done
        self._status_done = True
        return due

    def _set_ayt_answer(self, answer):
        self._ayt = answer if answer else None

    def _map_ec_el(self, ec, el):
        self._ec_el_mapped = True
        self._ec_byte = ec
        self._el_byte = el

    def _send_sb(self, opt, cmd, body, decoder):
        """Send IAC SB opt cmd body IAC SE, IAC doubled, as one flushed message."""
        msg = bytearray((op.CMD_IAC, op.CMD_SB))
        _put_escaped(msg, bytes((opt, cmd)))
        _put_escaped(msg, body)
        msg.append(op.CMD_IAC)
        msg.append(op.CMD_SE)
        return self._send_message(msg, decoder)

    def _send_or_is(self, opt, data, is_min):
        """Sort out a block of a SEND / IS option (TTYPE, TSPEED, XDISPLOC): op.SB_SEND for a
        SEND alone while our side is on, op.SB_IS for an IS of at least is_min bytes (its
        command included) while the peer's side is on (each as _sb_local() / _sb_remote()
        take it), else None, with its warning raised (otelnet_i_send_or_is())."""
        what = None
        if len(data) == 1 and data[0] == op.SB_SEND:
            if self._sb_local(opt):
                what = op.SB_SEND
            else:
                self._warn(WARN_SB_NOT_ON, opt)
        elif len(data) >= 1 and len(data) >= is_min and data[0] == op.SB_IS:
            if self._sb_remote(opt):
                what = op.SB_IS
            else:
                self._warn(WARN_SB_NOT_ON, opt)
        else:
            self._warn(WARN_SB_MALFORMED, opt)
        return what

    def _text_event(self, type, text):
        ev = Event(type)
        ev.text = bytes(text)
        self._emit(ev)

    def _offer(self, pairs):
        """Send several requests (verb, option, ...; at most OFFER_MAX) as one message and
        mark each pending."""
        rc = ERR
        valid = 0 < len(pairs) <= 2 * OFFER_MAX and len(pairs) % 2 == 0 and not self.ended
        msg = bytearray()
        i = 0
        while valid and i < len(pairs):
            verb = pairs[i]
            slot = self._find(pairs[i + 1])
            local = verb == op.CMD_WILL
            valid = slot is not None and verb in (op.CMD_WILL, op.CMD_DO) and \
                ((slot.us if local else slot.him) & Q_STATE) == Q_NO and \
                (slot.policy & (POLICY_LOCAL if local else POLICY_REMOTE)) != 0
            msg.append(op.CMD_IAC)
            msg.append(verb)
            msg.append(pairs[i + 1])
            i += 2
        if valid:
            rc = self._send_message(msg, False)
        i = 0
        while rc == OK and i < len(pairs):
            self._q_set(self._find(pairs[i + 1]), pairs[i] == op.CMD_WILL, Q_WANTYES)
            i += 2
        return rc

    # ── Input ────────────────────────────────────────────────────────────────

    def _begin_call(self):
        self._received = False
        self._ayt_done = False
        self._status_done = False

    def _receive(self):
        self._received = True
        self._rx_pos = 0
        self._rx_len = 0
        data = self._recv(len(self._rx))
        if data is None:
            self.end()
        elif len(data) > 0:
            n = min(len(data), len(self._rx))
            self._rx[0:n] = data[0:n]
            self._rx_len = n

    def _is_data_ahead(self):
        data = False
        if self._rx_pos + 1 < self._rx_len:
            nxt = self._rx[self._rx_pos + 1]
            data = nxt == op.CMD_IAC or \
                (self._ec_el_mapped and nxt in (op.CMD_EC, op.CMD_EL))
        return data

    def _decode_next(self):
        """The next raw byte through the parser (there is one): the data byte it gives, or
        -1. A CR held for text input that neither LF nor NUL follows comes out alone first,
        and the byte is left to decode next (RFC 854 allows only those two after CR)."""
        b = self._rx[self._rx_pos]
        if self._state == _ST_CR and b != op.NVT_LF and b != op.NVT_NUL:
            self._state = _ST_DATA
            out = op.NVT_CR
        else:
            self._rx_pos += 1
            out = self._process_byte(b)
        return out

    def _process_byte(self, b):
        """One raw byte through the parser: the data byte it gives, or -1."""
        out = -1
        st = self._state
        if st == _ST_DATA:
            if b == op.CMD_IAC:
                self._state = _ST_IAC
            elif b == op.NVT_CR and self._text_input and not self.bin_rx:
                # Held: the byte after it says what it is (set_text_input())
                self._state = _ST_CR
            elif b != op.NVT_NUL or self.bin_rx:
                out = b
        elif st == _ST_IAC:
            out = self._command(b)
        elif st == _ST_VERB:
            self._state = _ST_DATA
            self._negotiation(self._verb, b)
        elif st == _ST_SB:
            if b == op.CMD_IAC:
                self._state = _ST_SB_IAC
            else:
                self._sb_byte(b)
        elif st == _ST_SB_IAC:
            if b == op.CMD_SE:
                self._state = _ST_DATA
                self._sb_end()
            elif b == op.CMD_IAC:
                self._state = _ST_SB
                self._sb_byte(op.CMD_IAC)
            else:
                self._warn(WARN_SB_CUT, self._sb[0] if self._sb_len > 0 else None)
                out = self._command(b)
        elif st == _ST_CR:
            # LF or NUL (_decode_next() takes any other byte after a CR alone): CR LF is a
            # new line, read as LF; CR NUL is a carriage return alone, read as CR
            self._state = _ST_DATA
            out = op.NVT_LF if b == op.NVT_LF else op.NVT_CR
        else:
            self._state = _ST_DATA
        return out

    def _command(self, b):
        """The byte after an IAC: the data byte it gives (IAC IAC, a mapped EC/EL), or -1."""
        out = -1
        self._state = _ST_DATA
        if b == op.CMD_IAC:
            out = op.CMD_IAC
        elif b in (op.CMD_WILL, op.CMD_WONT, op.CMD_DO, op.CMD_DONT):
            self._verb = b
            self._state = _ST_VERB
        elif b == op.CMD_SB:
            self._state = _ST_SB
            self._sb_len = 0
            self._sb_count = 0
            self._sb_overflow = False
        elif b in (op.CMD_NOP, op.CMD_GA, op.CMD_DM):
            pass
        elif b == op.CMD_AYT:
            if self._ayt is None:
                self._command_event(b)
            elif not self._ayt_done:
                # The answer is data: escaped like write()'s, then flushed
                self._ayt_done = True
                self._end_message(not self.ended and self._put_data(self._ayt), True)
        elif b in (op.CMD_EC, op.CMD_EL):
            if self._ec_el_mapped:
                out = self._ec_byte if b == op.CMD_EC else self._el_byte
            else:
                self._command_event(b)
        elif b == op.CMD_EOR:
            if self.remote_enabled(op.OPT_EOR):
                self._emit(Event(EV_EOR))
            else:
                self._warn(WARN_OUT_OF_TURN, op.OPT_EOR)
        elif b in (op.CMD_IP, op.CMD_AO, op.CMD_BRK, op.CMD_EOF, op.CMD_SUSP, op.CMD_ABORT):
            self._command_event(b)
        elif b == op.CMD_SE:
            self._warn(WARN_OUT_OF_TURN, None)
        else:
            self._warn(WARN_UNKNOWN_COMMAND, None)
        return out

    def _command_event(self, cmd):
        ev = Event(EV_COMMAND)
        ev.command = cmd
        self._emit(ev)

    def _sb_byte(self, b):
        self._sb_count += 1
        if self._sb_len < len(self._sb):
            self._sb[self._sb_len] = b
            self._sb_len += 1
        else:
            self._sb_overflow = True
        if self._sb_count > self._give_up:
            self._state = _ST_DATA
            self._warn(WARN_SB_GIVEN_UP, self._sb[0])

    def _sb_end(self):
        if self._sb_len == 0:
            self._warn(WARN_SB_MALFORMED, None)
        elif self._sb_overflow:
            self._warn(WARN_SB_TOO_LONG, self._sb[0])
        else:
            opt = self._sb[0]
            slot = self._find(opt)
            if slot is None:
                self._warn(WARN_SB_NOT_ON, opt)
            elif slot.option.on_sb is not None:
                slot.option.on_sb(self, slot.state, memoryview(self._sb)[1:self._sb_len])
            elif self._sb_side_on(slot.us) or self._sb_side_on(slot.him):
                # An application's own option: no option code to start, and the application
                # applies the direction rule (with this setting, a side it asked for counts too).
                ev = Event(EV_SB)
                ev.sb_option = opt
                ev.sb_data = bytes(self._sb[1:self._sb_len])
                self._emit(ev)
            else:
                self._warn(WARN_SB_NOT_ON, opt)

    # ── Negotiation (RFC 1143) ───────────────────────────────────────────────

    def _negotiation(self, verb, opt):
        slot = self._find(opt)
        if opt == op.OPT_TM:
            self._one_shot(verb, opt)
        elif slot is None:
            if verb == op.CMD_DO:
                self._reply(op.CMD_WONT, opt)
            elif verb == op.CMD_WILL:
                self._reply(op.CMD_DONT, opt)
        elif verb in (op.CMD_DO, op.CMD_DONT):
            self._q_received(slot, True, verb == op.CMD_DO)
        else:
            self._q_received(slot, False, verb == op.CMD_WILL)

    def _one_shot(self, verb, opt):
        registered = self._find(opt) is not None
        if verb == op.CMD_DO:
            self._reply(op.CMD_WILL if registered else op.CMD_WONT, opt)
        elif verb in (op.CMD_WILL, op.CMD_WONT):
            if self._tm_outstanding > 0:
                self._tm_outstanding -= 1
                ev = Event(EV_TIMING_MARK)
                ev.timing_mark_will = verb == op.CMD_WILL
                self._emit(ev)
            else:
                if verb == op.CMD_WILL:
                    self._reply(op.CMD_DONT, opt)
                self._warn(WARN_OUT_OF_TURN, opt)

    def _q_received(self, slot, local, want_on):
        q = slot.us if local else slot.him
        state = q & Q_STATE
        opposite = (q & Q_OPPOSITE) != 0
        allowed = (slot.policy & (POLICY_LOCAL if local else POLICY_REMOTE)) != 0
        agree = op.CMD_WILL if local else op.CMD_DO
        refuse = op.CMD_WONT if local else op.CMD_DONT
        opt = slot.option.code
        if want_on:
            if state == Q_NO:
                if allowed:
                    self._q_set(slot, local, Q_YES)
                    self._reply(agree, opt)
                    self._q_settled(slot, local, False)
                else:
                    self._reply(refuse, opt)
            elif state == Q_WANTNO:
                self._q_set(slot, local, Q_YES if opposite else Q_NO)
                self._warn(WARN_NEGOTIATION, opt)
                self._q_settled(slot, local, False)
            elif state == Q_WANTYES:
                if opposite:
                    self._q_set(slot, local, Q_WANTNO)
                    self._reply(refuse, opt)
                else:
                    self._q_set(slot, local, Q_YES)
                    self._q_settled(slot, local, False)
        else:
            if state == Q_YES:
                self._q_set(slot, local, Q_NO)
                self._reply(refuse, opt)
                self._q_settled(slot, local, False)
            elif state == Q_WANTNO:
                if opposite:
                    self._q_set(slot, local, Q_WANTYES)
                    self._reply(agree, opt)
                else:
                    self._q_set(slot, local, Q_NO)
                    self._q_settled(slot, local, False)
            elif state == Q_WANTYES:
                self._q_set(slot, local, Q_NO)
                self._q_settled(slot, local, not opposite)

    def _q_set(self, slot, local, q):
        side = slot.us if local else slot.him
        side = (side & (Q_STARTED | Q_REPORTED)) | (q & (Q_STATE | Q_OPPOSITE))
        if local:
            slot.us = side
        else:
            slot.him = side
        if slot.option.code == op.OPT_BINARY:
            state = side & Q_STATE
            if local:
                self.bin_tx = state == Q_YES
            else:
                self.bin_rx = state in (Q_YES, Q_WANTNO)

    def _q_settled(self, slot, local, refused):
        """Tell the option's code and the handler, each when the settled state changed from
        what they were last told (the option's code may have been told "on" already, by
        _sb_take()), and the handler when our request was refused."""
        side = slot.us if local else slot.him
        on = (side & Q_STATE) == Q_YES
        started = (side & Q_STARTED) != 0
        reported = (side & Q_REPORTED) != 0
        # Both are told now: the state and the queue bit stay.
        side = (side & (Q_STATE | Q_OPPOSITE)) | ((Q_STARTED | Q_REPORTED) if on else 0)
        if local:
            slot.us = side
        else:
            slot.him = side
        if on != started and slot.option.on_change is not None:
            slot.option.on_change(self, slot.state, local, on)
        if (on != reported or refused) and not self.ended:
            ev = Event(EV_OPTION)
            ev.option_code = slot.option.code
            ev.option_local = local
            ev.option_on = on
            ev.option_refused = refused
            self._emit(ev)

    def _reply(self, verb, opt):
        self._send_message(bytes((op.CMD_IAC, verb, opt)), True)

    def _request(self, opt, local, on, decoder):
        """A request; from an option's code on the receive path (decoder), a failed send
        ends the connection."""
        rc = ERR
        slot = self._find(opt)
        if slot is not None and not self.ended and opt != op.OPT_TM and \
                (slot.policy & (POLICY_LOCAL if local else POLICY_REMOTE)) != 0:
            q = slot.us if local else slot.him
            state = q & Q_STATE
            opposite = (q & Q_OPPOSITE) != 0
            nxt = q & (Q_STATE | Q_OPPOSITE)
            verb = 0
            if on:
                if state == Q_NO:
                    nxt = Q_WANTYES
                    verb = op.CMD_WILL if local else op.CMD_DO
                elif state == Q_WANTNO and not opposite:
                    nxt = Q_WANTNO | Q_OPPOSITE
                elif state == Q_WANTYES and opposite:
                    nxt = Q_WANTYES
            else:
                if state == Q_YES:
                    nxt = Q_WANTNO
                    verb = op.CMD_WONT if local else op.CMD_DONT
                elif state == Q_WANTYES and not opposite:
                    nxt = Q_WANTYES | Q_OPPOSITE
                elif state == Q_WANTNO and opposite:
                    nxt = Q_WANTNO
            rc = OK
            if verb != 0:
                rc = self._send_message(bytes((op.CMD_IAC, verb, opt)), decoder)
            if rc == OK:
                self._q_set(slot, local, nxt)
        return rc


def _put_escaped(msg, data):
    """Append data to msg with every 0xFF doubled."""
    for b in data:
        msg.append(b)
        if b == op.CMD_IAC:
            msg.append(b)


def sb_none(t, state, data):
    """on_sb of an option that has no subnegotiation: every block is malformed."""
    t._warn(WARN_SB_MALFORMED, t._sb[0])
