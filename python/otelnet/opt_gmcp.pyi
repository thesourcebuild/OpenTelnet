from otelnet.core import Option, Telnet

option: Option

def send(t: Telnet, package: bytes | bytearray, data: bytes | bytearray = ...) -> int: ...
