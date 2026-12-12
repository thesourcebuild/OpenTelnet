from otelnet.core import Option, Telnet

class State:
    display: bytes
    def __init__(self, display: bytes = ...) -> None: ...

option: Option

def request(t: Telnet) -> int: ...
