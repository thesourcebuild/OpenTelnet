"""Types of core.py, which has no annotations so that it also runs on MicroPython."""

from collections.abc import Callable

OK: int
ERR: int
POLICY_LOCAL: int
POLICY_REMOTE: int
POLICY_ONE_SHOT: int
ROLE_NONE: int
ROLE_SERVER: int
ROLE_CLIENT: int
SB_GIVE_UP_DEFAULT: int
MSG_BUF: int
OFFER_MAX: int

EV_NONE: int
EV_WINDOW: int
EV_TTYPE: int
EV_XDISPLOC: int
EV_CHARSET: int
EV_TSPEED: int
EV_ENVIRON: int
EV_COMMAND: int
EV_OPTION: int
EV_COMPORT: int
EV_LINEMODE: int
EV_LFLOW: int
EV_EOR: int
EV_TIMING_MARK: int
EV_STATUS: int
EV_SB: int
EV_WARNING: int
EV_MSSP: int
EV_GMCP: int
EV_ZMP: int

WARN_NONE: int
WARN_NEGOTIATION: int
WARN_SB_TOO_LONG: int
WARN_SB_GIVEN_UP: int
WARN_SB_CUT: int
WARN_SB_NOT_ON: int
WARN_SB_MALFORMED: int
WARN_UNKNOWN_COMMAND: int
WARN_OUT_OF_TURN: int

Q_NO: int
Q_YES: int
Q_WANTNO: int
Q_WANTYES: int
Q_STATE: int
Q_STARTED: int
Q_REPORTED: int
Q_OPPOSITE: int

def warning_name(code: int) -> str: ...

class Event:
    type: int
    window_width: int
    window_height: int
    text: bytes
    tspeed_tx: int
    tspeed_rx: int
    env_option: int
    env_cmd: int
    env_kind: int
    env_name: bytes
    env_has_value: bool
    env_value: bytes
    env_index: int
    env_count: int
    command: int
    option_code: int
    option_local: bool
    option_on: bool
    option_refused: bool
    comport_command: int
    comport_value: int
    comport_query: bool
    comport_text: bytes
    linemode_what: int
    linemode_mode: int
    linemode_forward: bool
    linemode_function: int
    linemode_flags: int
    linemode_value: int
    lflow_mode: int
    timing_mark_will: bool
    status_verb: int
    status_option: int
    status_sb: bytes
    status_index: int
    status_count: int
    sb_option: int
    sb_data: bytes
    mssp_name: bytes
    mssp_value: bytes
    mssp_index: int
    mssp_count: int
    gmcp_package: bytes
    gmcp_data: bytes
    zmp_data: bytes
    zmp_argc: int
    warning_code: int
    warning_option: int
    warning_has_option: bool
    def __init__(self, type: int) -> None: ...

OnChange = Callable[["Telnet", object, bool, bool], object]
OnSb = Callable[["Telnet", object, memoryview], object]

class Option:
    code: int
    min_sb: int
    on_change: OnChange | None
    on_sb: OnSb | None
    state_needed: int
    def __init__(
        self,
        code: int,
        min_sb: int = ...,
        on_change: OnChange | None = ...,
        on_sb: OnSb | None = ...,
        state_needed: int = ...,
    ) -> None: ...

class _Slot:
    option: Option
    state: object
    policy: int
    us: int
    him: int

Handler = Callable[["Telnet", Event], object]
Recv = Callable[[int], bytes | None]
Send = Callable[[bytes | bytearray | memoryview], bool]
Flush = Callable[[], bool]

class Telnet:
    bin_tx: bool
    bin_rx: bool
    role: int
    ended: bool
    _slots: list[_Slot]
    _sb: bytearray
    def __init__(
        self,
        recv: Recv,
        send: Send,
        flush: Flush | None = ...,
        rx_size: int = ...,
        sb_size: int = ...,
        max_options: int = ...,
    ) -> None: ...
    def init(
        self,
        recv: Recv,
        send: Send,
        flush: Flush | None = ...,
        rx_size: int = ...,
        sb_size: int = ...,
        max_options: int = ...,
    ) -> int: ...
    def use(self, option: Option, state: object = ..., policy: int = ...) -> int: ...
    def set_handler(self, fn: Handler | None) -> None: ...
    def set_sb_give_up(self, n: int) -> None: ...
    def set_sb_while_asked(self, on: bool) -> None: ...
    def set_text_input(self, on: bool) -> None: ...
    def available(self) -> int: ...
    def read(self) -> int: ...
    def read_into(self, buf: bytearray | memoryview) -> int: ...
    def pending(self) -> bool: ...
    def write(self, data: bytes | bytearray) -> int: ...
    def write_text(self, data: bytes | bytearray) -> int: ...
    def flush(self) -> int: ...
    def send_command(self, cmd: int) -> int: ...
    def send_sb(self, option: int, data: bytes | bytearray) -> int: ...
    def end(self) -> None: ...
    def request_local(self, opt: int, on: bool) -> int: ...
    def request_remote(self, opt: int, on: bool) -> int: ...
    def local_enabled(self, opt: int) -> bool: ...
    def remote_enabled(self, opt: int) -> bool: ...
    def send_timing_mark(self) -> int: ...
    def _find(self, code: int) -> _Slot | None: ...
    def _emit(self, ev: Event) -> None: ...
    def _warn(self, code: int, option: int) -> None: ...
    def _send_message(self, data: bytes | bytearray, decoder: bool) -> int: ...
    def _status_due(self) -> bool: ...
    def _set_ayt_answer(self, answer: bytes | None) -> None: ...
    def _map_ec_el(self, ec: int, el: int) -> None: ...
    def _send_sb(
        self, opt: int, cmd: int, body: bytes | bytearray | memoryview, decoder: bool
    ) -> int: ...
    def _text_event(self, type: int, text: bytes | bytearray | memoryview) -> None: ...
    def _request(self, opt: int, local: bool, on: bool, decoder: bool) -> int: ...
    def _offer(self, pairs: tuple[int, ...] | list[int]) -> int: ...

def _put_escaped(msg: bytearray, data: bytes | bytearray | memoryview) -> None: ...
def sb_none(t: Telnet, state: object, data: memoryview) -> None: ...
