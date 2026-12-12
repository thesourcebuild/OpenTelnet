from otelnet.core import Option, Telnet

class State:
    restart: int
    def __init__(self, restart: int = ...) -> None: ...

option: Option

def send(t: Telnet, mode: int) -> int: ...
def set_restart(t: Telnet, mode: int) -> int: ...
