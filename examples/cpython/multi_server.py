#!/usr/bin/env python3
"""
OpenTelnet example: a Telnet server on CPython that serves several clients at once, in one
thread. Each client has its own connection and its own session; one loop waits on all of them
and on the listening socket with port_cpython.wait_any(). A resize or a command from one
client reaches only its own session (the log shows which, as "[n]"). When every place is
taken, new clients are turned away.

    python examples/cpython/multi_server.py [port]  (2323 when left out)
"""

import os
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(_HERE, "..", "python"))
sys.path.insert(0, os.path.join(_HERE, "..", "..", "python"))

from example_session import Session  # noqa: E402
from otelnet import core, port_cpython  # noqa: E402
from server import DEFAULT_PORT, LOOP_WAIT, log, now_ms, parse_port  # noqa: E402

SESSIONS = 4  # the clients served at once


def accept_client(listener, conns, sessions):
    """A client waits: it gets a free place, or is turned away when none is left."""
    if None not in conns:
        log("Every place is taken: %d client(s) turned away" % listener.refuse_waiting())
    else:
        place = conns.index(None)
        conn = listener.accept(0)
        if conn is not None:
            session = Session(conn.recv, conn.send, log, now_ms, "[%d] " % (place + 1))
            conn.attach(session.srv.t)
            if session.start() == core.OK:
                conns[place] = conn
                sessions[place] = session
                session.log.line("client connected")
            else:
                conn.close()


def serve(listener):
    """Serve up to SESSIONS clients at once, until Ctrl+C."""
    conns = [None] * SESSIONS
    sessions = [None] * SESSIONS
    try:
        while True:
            if port_cpython.wait_any([listener] + conns, LOOP_WAIT) > 0:
                if listener.ready:
                    accept_client(listener, conns, sessions)
                for i in range(SESSIONS):
                    if conns[i] is not None and conns[i].ready and \
                            sessions[i].poll() != core.OK:
                        conns[i].close()
                        sessions[i].log.line("client gone")
                        conns[i] = None
                        sessions[i] = None
    except KeyboardInterrupt:
        pass
    for conn in conns:
        if conn is not None:
            conn.close()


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
        log("OpenTelnet example multi-session server on port %d, %d clients at once"
            % (port, SESSIONS))
        serve(listener)
        listener.close()
    return rc


if __name__ == "__main__":
    sys.exit(main())
