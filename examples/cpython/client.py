#!/usr/bin/env python3
"""
OpenTelnet example: a Telnet client for the console on CPython (POSIX terminals, the Windows
console). The console is put in raw mode, and each key goes to the client session
(examples/python/example_client.py). The window size goes to the server (NAWS), and again on
each resize; $TERM is the terminal type, $USER (Windows: %USERNAME%) the USER variable.
Ctrl-] opens the telnet> prompt.

    python examples/cpython/client.py host [port] [-a] [-c] [-v]
      port  2323 when left out
      -a    take a subnegotiation for an option offered but not yet agreed, as BSD telnet
            does (servers that send SEND without answering WILL, such as telnetlib3's)
      -c    offer COM-PORT (to an RFC 2217 access server such as the bridges)
      -v    show every event
"""

import os
import shutil
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(_HERE, "..", "python"))
sys.path.insert(0, os.path.join(_HERE, "..", "..", "python"))

from example_client import Client  # noqa: E402
from otelnet import core, port_cpython  # noqa: E402

DEFAULT_PORT = 2323
KEY_POLL = 0.02         # how long the loop waits on the server before it looks at the keyboard
CONNECT_TIMEOUT = 10.0
LINE_SPEED = 38400      # the line speed reported (TSPEED)

if sys.platform == "win32":
    import ctypes
    import msvcrt

    _ENABLE_PROCESSED_OUTPUT = 0x0001
    _ENABLE_VIRTUAL_TERMINAL_PROCESSING = 0x0004
    _ENABLE_WINDOW_INPUT = 0x0008
    _ENABLE_VIRTUAL_TERMINAL_INPUT = 0x0200

    class Console:
        """The Windows console: raw input (Ctrl-C included, keys as VT sequences) read with
        msvcrt as UTF-8 bytes, and VT output."""

        def __init__(self):
            self._kernel = ctypes.windll.kernel32
            self._in = self._kernel.GetStdHandle(-10)
            self._out = self._kernel.GetStdHandle(-11)
            self._in_mode = ctypes.c_uint32()
            self._out_mode = ctypes.c_uint32()
            self._kernel.GetConsoleMode(self._in, ctypes.byref(self._in_mode))
            self._kernel.GetConsoleMode(self._out, ctypes.byref(self._out_mode))
            self._kernel.SetConsoleMode(self._in, _ENABLE_WINDOW_INPUT |
                                        _ENABLE_VIRTUAL_TERMINAL_INPUT)
            self._kernel.SetConsoleMode(self._out, self._out_mode.value |
                                        _ENABLE_PROCESSED_OUTPUT |
                                        _ENABLE_VIRTUAL_TERMINAL_PROCESSING)
            self._keys = bytearray()

        def close(self):
            self._kernel.SetConsoleMode(self._in, self._in_mode)
            self._kernel.SetConsoleMode(self._out, self._out_mode)

        def read_key(self):
            while not self._keys and msvcrt.kbhit():
                self._keys += msvcrt.getwch().encode("utf-8", "replace")
            return self._keys.pop(0) if self._keys else -1

        def resized(self):
            return False  # the loop compares the size itself

else:
    import select
    import signal
    import termios
    import tty

    class Console:
        """A POSIX terminal in raw mode; SIGWINCH says when the window changed."""

        def __init__(self):
            self._fd = sys.stdin.fileno()
            self._saved = termios.tcgetattr(self._fd)
            tty.setraw(self._fd)
            self._resized = False
            signal.signal(signal.SIGWINCH, self._on_winch)

        def _on_winch(self, signum, frame):
            self._resized = True

        def close(self):
            termios.tcsetattr(self._fd, termios.TCSAFLUSH, self._saved)

        def read_key(self):
            key = -1
            if select.select([self._fd], [], [], 0)[0]:
                data = os.read(self._fd, 1)
                key = data[0] if data else -1
            return key

        def resized(self):
            resized = self._resized
            self._resized = False
            return resized


def write(data):
    sys.stdout.buffer.write(data)
    sys.stdout.buffer.flush()


def now_ms():
    return int(time.monotonic() * 1000)


def run(host, port, comport, verbose, sb_while_asked):
    rc = 1
    conn = port_cpython.connect(host, port, CONNECT_TIMEOUT)
    if conn is None:
        print("Could not connect to %s port %d" % (host, port), file=sys.stderr)
    else:
        console = Console()
        size = shutil.get_terminal_size()
        write(b"Connected to %s. The escape key is Ctrl-].\r\n" % host.encode())
        client = Client(conn.recv, conn.send, console.read_key, write, now_ms)
        conn.attach(client.cli.t)
        user = os.environ.get("USERNAME" if sys.platform == "win32" else "USER")
        if client.start(os.environ.get("TERM", "VT100").encode(), user.encode() if user else None,
                        size.columns, size.lines, LINE_SPEED, comport, verbose,
                        sb_while_asked) == core.OK:
            rc = 0
            while conn.wait(KEY_POLL) >= 0 and client.poll() == core.OK:
                new_size = shutil.get_terminal_size()
                if console.resized() or new_size != size:
                    size = new_size
                    client.set_window(size.columns, size.lines)
        conn.close()
        console.close()
        print("\nConnection closed.")
    return rc


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("-")]
    flags = [a for a in sys.argv[1:] if a.startswith("-")]
    port = int(args[1]) if len(args) > 1 and args[1].isdigit() else DEFAULT_PORT
    rc = 2
    if len(args) not in (1, 2) or not 1 <= port <= 65535 or \
            any(f not in ("-a", "-c", "-v") for f in flags):
        print("Usage: %s host [port] [-a] [-c] [-v]" % sys.argv[0], file=sys.stderr)
    else:
        rc = run(args[0], port, "-c" in flags, "-v" in flags, "-a" in flags)
    return rc


if __name__ == "__main__":
    sys.exit(main())
