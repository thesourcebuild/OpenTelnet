from otelnet.core import Flush, Recv, Send, Telnet
from otelnet.opt_naws import State

SLOTS: int
AYT_ANSWER: bytes

class Server:
    t: Telnet
    naws: State
    def __init__(
        self,
        recv: Recv,
        send: Send,
        flush: Flush | None = ...,
        rx_size: int = ...,
        sb_size: int = ...,
        max_options: int = ...,
    ) -> None: ...
    def negotiate(self) -> int: ...
    def set_ayt_answer(self, answer: bytes | None) -> None: ...
    def map_ec_el(self, ec: int, el: int) -> None: ...
    def end_record(self) -> int: ...
