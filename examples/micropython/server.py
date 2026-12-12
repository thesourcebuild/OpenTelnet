"""
OpenTelnet example: a Telnet server on MicroPython (Pico W, ESP32, ... and the unix port) that
serves one client at a time; a client that comes while a session runs is turned away. Each
client gets the example session (examples/python/example_session.py): a line echo with every
option OpenTelnet implements, "info" showing what its terminal told the server.

On a board, copy (mpremote cp, or Thonny):
  - the otelnet package: python/otelnet/*.py (or their .mpy files from mpy-cross), without
    port_cpython.py, into /otelnet/;
  - micropython/otelnet_port_mp.py, examples/python/example_log.py and example_session.py,
    and this folder's example_wifi.py;
  - wifi_credentials.py: a copy of wifi_credentials.example.py with your network;
  - this file, as main.py to run it at boot.
Then: telnet <the board's address> 2323. On the unix port: micropython server.py, from a folder
where all of these can be imported.
"""

import time

import example_wifi
import otelnet_port_mp as port
from example_session import Session
from otelnet import core

PORT = 2323

# The longest one wait: the loop gets back to its work (turning clients away) this often
LOOP_WAIT_MS = 1000


def log(line):
    print(line)


def serve(listener):
    """Serve clients one after another."""
    while True:
        conn = listener.accept(LOOP_WAIT_MS)
        if conn is not None:
            log("Client connected")
            session = Session(conn.recv, conn.send, log, time.ticks_ms, "", time.ticks_diff)
            conn.attach(session.srv.t)
            if session.start() == core.OK:
                while conn.wait(LOOP_WAIT_MS) >= 0 and session.poll() == core.OK:
                    turned = listener.refuse_waiting()  # one session at a time
                    if turned:
                        log("Turned away %d client(s): a session runs" % turned)
            conn.close()
            log("Client gone")


def main():
    address = example_wifi.connect()
    listener = port.listen(PORT) if address is not None else None
    if address is None:
        print("Could not join the WiFi network")
    elif listener is None:
        print("Could not listen on port %d" % PORT)
    else:
        print("OpenTelnet example server on %s, port %d" % (address, PORT))
        try:
            serve(listener)
        finally:
            listener.close()


main()
