from otelnet.core import Option, Telnet

class Var:
    kind: int
    name: bytes
    value: bytes
    undefined: bool
    def __init__(self, kind: int, name: bytes, value: bytes = ..., undefined: bool = ...) -> None: ...

class State:
    vars: list[Var]
    is_sent: bool
    reversed: bool
    def __init__(self, vars: list[Var] | tuple[Var, ...] = ...) -> None: ...

new_option: Option
old_option: Option

def request(t: Telnet, opt: int, vars: list[Var] | tuple[Var, ...] = ...) -> int: ...
def info(t: Telnet, opt: int, var: Var) -> int: ...
