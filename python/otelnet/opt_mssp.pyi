from otelnet.core import Option

class State:
    vars: list[tuple[bytes, bytes]]
    def __init__(self, vars: list[tuple[bytes, bytes]] | tuple[tuple[bytes, bytes], ...] = ...) -> None: ...

option: Option
