from otelnet.core import Option, Telnet

class State:
    width: int
    height: int
    have_size: bool
    def __init__(self) -> None: ...

option: Option

def set_window(t: Telnet, width: int, height: int) -> int: ...
