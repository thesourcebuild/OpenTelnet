#!/usr/bin/env python3
"""
OpenTelnet example: a Telnet server on CPython that serves one client at a time; the next ones
wait in the listen backlog. Each client gets the example session
(examples/python/example_session.py): a line echo with every option OpenTelnet implements,
"info" showing what its terminal told the server. Every event is logged here.

    python examples/cpython/server.py [port]        (2323 when left out)
    telnet localhost 2323
"""

import os
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(_HERE, "..", "python"))        # example_session, example_log
sys.path.insert(0, os.path.join(_HERE, "..", "..", "python"))  # the otelnet package

from example_session import Session  # noqa: E402
from otelnet import core, port_cpython  # noqa: E402

DEFAULT_PORT = 2323

# The longest one wait, in seconds: the loop (and Ctrl+C on Windows) gets its turn this often
LOOP_WAIT = 1.0


def now_ms():
    return int(time.monotonic() * 1000)


def log(line):
    print(line, flush=True)


def parse_port(text):
    """The TCP port in text (decimal), or 0 when it is not one of 1..65535."""
    port = int(text) if text.isascii() and text.isdigit() else 0
    return port if 1 <= port <= 65535 else 0


def serve(listener):
    """Serve clients one after another, until Ctrl+C."""
    try:
        while True:
            conn = listener.accept(LOOP_WAIT)
            if conn is not None:
                log("Client connected")
                session = Session(conn.recv, conn.send, log, now_ms)
                conn.attach(session.srv.t)
                if session.start() == core.OK:
                    while conn.wait(LOOP_WAIT) >= 0 and session.poll() == core.OK:
                        pass  # the session answers whatever came
                conn.close()
                log("Client gone")
    except KeyboardInterrupt:
        pass


def main():
    rc = 0
    port = parse_port(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_PORT
    listener = port_cpython.listen(port) if port else None
    if port == 0:
        print("Invalid port '%s' (expected 1..65535)" % sys.argv[1], file=sys.stderr)
        rc = 1
    elif listener is None:
        print("Could not listen on port %d" % port, file=sys.stderr)
        rc = 1
    else:
        log("OpenTelnet example server on port %d (telnet localhost %d)" % (port, port))
        serve(listener)
        listener.close()
    return rc


if __name__ == "__main__":
    sys.exit(main())
