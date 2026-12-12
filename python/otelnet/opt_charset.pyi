from otelnet.core import Option, Telnet

class State:
    names: list[bytes]
    requested: bool
    def __init__(self, names: list[bytes] | tuple[bytes, ...] = ...) -> None: ...

option: Option

def request(t: Telnet) -> int: ...
