from otelnet.core import Option, Telnet

class State:
    tx: int
    rx: int
    def __init__(self, tx: int = ..., rx: int = ...) -> None: ...

option: Option

def request(t: Telnet) -> int: ...
