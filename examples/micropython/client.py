"""
OpenTelnet example: a Telnet client on MicroPython. The board's console (the USB serial
REPL, or the terminal on the unix port) is bridged to a Telnet host: what the host sends is
shown, and what is typed goes to it, through the client session
(examples/python/example_client.py). Ctrl-] opens the telnet> prompt; "quit" there ends.

Set HOST and PORT below (they are not credentials). On a board, copy what server.py lists
(with example_client.py in place of example_session.py), and this file.
"""

import select
import sys
import time

import example_wifi
import otelnet_port_mp as port
from example_client import Client
from otelnet import core

HOST = "192.168.1.10"  # the Telnet host to connect to
PORT = 2323
CONNECT_TIMEOUT_MS = 10000
KEY_POLL_MS = 20       # how long the loop waits on the host before it looks at the keyboard

TERM = b"VT100"        # what a serial terminal program usually is
WIDTH = 80             # a serial console can't report its size: the usual one
HEIGHT = 24
# Take a subnegotiation for an option offered but not yet agreed, as BSD telnet does: for
# hosts that send SEND without answering our WILL, such as telnetlib3's server.
SB_WHILE_ASKED = False


class Console:
    """The console: keys without waiting (select.poll on stdin), bytes out on stdout."""

    def __init__(self):
        self._poll = select.poll()
        self._poll.register(sys.stdin, select.POLLIN)
        self._out = sys.stdout.buffer if hasattr(sys.stdout, "buffer") else sys.stdout

    def read_key(self):
        key = -1
        for _ in self._poll.ipoll(0):
            data = sys.stdin.buffer.read(1) if hasattr(sys.stdin, "buffer") else \
                sys.stdin.read(1).encode()
            key = data[0] if data else -1
        return key

    def write(self, data):
        self._out.write(data)


def main():
    address = example_wifi.connect()
    conn = port.connect(HOST, PORT, CONNECT_TIMEOUT_MS) if address is not None else None
    if address is None:
        print("Could not join the WiFi network")
    elif conn is None:
        print("Could not connect to %s port %d" % (HOST, PORT))
    else:
        console = Console()
        console.write(b"Connected to %s. The escape key is Ctrl-].\r\n" % HOST.encode())
        client = Client(conn.recv, conn.send, console.read_key, console.write, time.ticks_ms,
                        time.ticks_diff)
        conn.attach(client.cli.t)
        if client.start(TERM, None, WIDTH, HEIGHT, sb_while_asked=SB_WHILE_ASKED) == core.OK:
            while conn.wait(KEY_POLL_MS) >= 0 and client.poll() == core.OK:
                pass  # the session moves bytes both ways
        conn.close()
        print("\nConnection closed.")


main()
