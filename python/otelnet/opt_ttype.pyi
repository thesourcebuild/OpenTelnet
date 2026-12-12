from otelnet.core import Option, Telnet

class State:
    names: list[bytes]
    next: int
    def __init__(self, names: list[bytes] | tuple[bytes, ...] = ...) -> None: ...

option: Option

def request(t: Telnet) -> int: ...
