# OpenTelnet examples

Three programs, on every platform OpenTelnet has a port for:

- **Server**: a line echo with every option a terminal reports. `info` shows the client what
  its terminal told the server (window, terminal type, speed, X display, character set, line
  mode, environment); `quit` ends. Every event is logged on the console.
- **Client**: a Telnet client on a console. Keys go to the server one at a time, or a line at a
  time in line mode (edited locally). Ctrl-] opens a `telnet>` prompt (`help` lists its
  commands: AYT, IP, BRK, TIMING-MARK, STATUS, the COM-PORT settings, `quit`).
- **COM-PORT bridge** (boards): an RFC 2217 access server on the board's UART, for
  pyserial's `rfc2217://` or the example clients with `-c`.

The desktop and CPython servers also come as a **multi-session server**: several clients at
once in one thread, each with its own connection, memory and handler, in one wait.

| Folder | Platform | Programs |
| --- | --- | --- |
| `desktop/` | POSIX sockets, Winsock (C) | `server`, `multi_server`, `client` |
| `cpython/` | CPython 3.9+ | `server.py`, `multi_server.py`, `client.py` |
| `micropython/` | MicroPython boards, unix port | `server.py`, `client.py` |
| `esp-idf/` | ESP32 (ESP-IDF 5 or 6) | `server`, `client`, `comport_bridge` |
| `pico/` | Pico W, Pico 2 W (Pico SDK 2) | `server`, `client`, `comport_bridge` |
| `arduino/` | ESP32, Pico W, UNO R4 WiFi | `server`, `client`, `comport_bridge` |

The C programs share their protocol code in `common/` (the session, the client, the bridge,
COM-PORT and the event log); the Python ones share `python/`. Every example prints text from
the peer with non-printable bytes as `\xNN`, and at most one warning line per second.

## Building and running

**Desktop** (built with OpenTelnet's CMake project, `OTELNET_BUILD_EXAMPLES`, on by default):

```sh
cmake -S . -B build && cmake --build build
build/examples/desktop/otelnet_example_server [port]          # 2323 by default
build/examples/desktop/otelnet_example_client host [port] [-a] [-c] [-v]
```

**CPython**: `python examples/cpython/server.py [port]`, `client.py host [port] [-a] [-c] [-v]`.

The clients' `-c` offers COM-PORT, `-v` shows every event, and `-a` takes a subnegotiation
for an option offered but not yet agreed, as BSD telnet does (`otelnet_set_sb_while_asked()`):
for servers that send SEND without answering the client's WILL, such as telnetlib3's.

**Boards** need your WiFi network: copy `wifi_credentials.example.h` (MicroPython:
`wifi_credentials.example.py`) to `wifi_credentials.h` next to it and set it there. That file
is ignored by git. The clients connect to the host set at the top of their source (it is not
a credential), where `CLIENT_SB_WHILE_ASKED` (MicroPython: `SB_WHILE_ASKED`) is `-a`.

- **ESP-IDF**: `idf.py build flash monitor` in the example's folder.
- **Pico W**: configure with the Pico SDK (`-DPICO_BOARD=pico2_w` for the Pico 2 W), build,
  and copy the `.uf2` to the board.
- **Arduino**: install OpenTelnet as a library, open the sketch, set the board.
- **MicroPython**: copy the `otelnet` package (`python/otelnet/*.py` without
  `port_cpython.py`), `micropython/otelnet_port_mp.py`, `examples/python/example_*.py`, this
  folder's `example_wifi.py`, `wifi_credentials.py` and the example (as `main.py` to run it at
  boot).

Then `telnet <address> 2323`, or for a bridge `rfc2217://<address>:2217` (pyserial:
`serial.serial_for_url("rfc2217://<address>:2217")`).

## One session at a time

The single-session servers differ in what they do with a second client, as their ports do:

| Platform | A client that comes while a session runs |
| --- | --- |
| Desktop, CPython | waits in the listen backlog |
| ESP-IDF, MicroPython | is turned away at once |
| Pico W | waits while the session's client is probed; takes over if that one answers with a reset (it dropped the connection), is turned away after 2 s otherwise |
| Arduino | takes over once the session's client has gone, is turned away while it is there |
