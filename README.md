# OpenTelnet

The Telnet protocol (RFC 854, RFC 1143) and its options, for servers and clients: plain
C99 with static memory, and a Python twin for CPython and MicroPython that behaves the same
and passes the same tests.

- **No I/O inside.** A port gives each connection its `recv`, `send` and `flush`; ports for
  sockets, ESP-IDF, the Pico W, Arduino, CPython and MicroPython come with it.
- **No heap, no recursion, one `return` per function** (MISRA C:2012 Rules 15.5 and 17.2).
  The caller gives each connection its memory (`otelnet_mem_t`), and there is no global
  state, so a program runs as many connections as its memory allows.
- **Lazy, in-order decoding.** `otelnet_available()` decodes only up to the next data
  byte, so every event and every automatic reply comes after the data sent before it
  (RFC 860 asks this of TIMING-MARK).
- **One event handler per connection,** called in stream order: window size, terminal
  type, environment, commands, option changes, warnings. The handler may send, but must
  not read; `otelnet_available()`, `otelnet_read()` and `otelnet_read_into()` refuse there.
- **Not here:** TCP Urgent and the Synch (DM is a no-op), and GA, which OpenTelnet never
  sends.

## Status

Version 0.1.1, in development. Done, in C and Python: the codes (every IANA option), the
core, the server and client roles, and the options BINARY, ECHO, SGA, STATUS, TIMING-MARK,
TTYPE, EOR, NAWS, TSPEED, LFLOW, LINEMODE, XDISPLOC, NEW-ENVIRON, the old ENVIRON (with
RFC 1571's rules for peers that swap VAR and VALUE), CHARSET and COM-PORT; the ports:
sockets (POSIX, Winsock, ESP-IDF), the Pico W, Arduino, CPython and MicroPython; and the
examples (see [examples/README.md](examples/README.md)): a server, a client and, on the
boards, an RFC 2217 COM-PORT bridge for every port.

## Ports

Each port gives a connection its I/O and adds what a program around it needs: listening,
accepting, connecting, and waiting for input. Receiving never waits; a send waits for room
but gives up once the whole call has taken 5 s, so a peer that stops reading ends its
session. Connections have no Nagle delay and have TCP keepalive (MicroPython, which can't
set it up, sends a Telnet NOP to a silent peer instead).

| Port | Files | Waiting | One session at a time |
| --- | --- | --- | --- |
| Sockets: POSIX, Winsock, ESP-IDF | `ports/socket/otelnet_socket.{c,h}` (CMake `otelnet_socket`; ESP-IDF component `ports/esp_idf/otelnet`) | `otelnet_socket_wait()`, `otelnet_socket_wait_any()` | `otelnet_socket_refuse_waiting()`, or the listen backlog |
| Pico W, Pico 2 W (lwIP raw) | `ports/pico_w/otelnet_pico_w.{c,h}` (CMake `otelnet_pico_w`) | the main loop polls | `otelnet_pico_server_t`: a waiting client takes over when the session's client answers a probe with a reset |
| Arduino (ESP32, Pico W, UNO R4 WiFi) | `src/otelnet_arduino.{cpp,h}` | `loop()` polls | `otelnet_arduino_server_t`: a new client takes over once the session's client has gone |
| CPython | `python/otelnet/port_cpython.py` | `Connection.wait()`, `wait_any()` | `Listener.refuse_waiting()`, or the listen backlog |
| MicroPython | `micropython/otelnet_port_mp.py` | `Connection.wait()`, `wait_any()` | `Listener.refuse_waiting()` |

Many sessions at once: one connection object and one `otelnet_mem_t` per client, and one
loop over `wait_any()` with the listening socket in the same wait (the Pico W and Arduino
ports: each connection taken from the application's own accept code).

## Replies to a flood

Every reply OpenTelnet sends by itself is bounded by what caused it. The largest, measured
with the example server's and client's options (both languages behave the same):

| Input | Bytes in | Bytes out |
| --- | --- | --- |
| AYT (the server's default answer) | 2 | 9, once per decoding call however many come |
| STATUS SEND | 6 | 6 + 2 per option side that is on (36 with the example server's); once per decoding call |
| LINEMODE SLC "0 DEFAULT 0" (all the characters, asked of the server) | 9 | 96; up to 126 when every character is 0xFF (disabled, and doubled) |
| WILL LINEMODE (the server's opening: DO, and the MODE it asks for) | 3 | 10 |
| TTYPE SEND (the client) | 6 | 6 + the name: at most 46 with RFC 1091's 40-character names |
| TSPEED SEND (the client) | 6 | at most 27 |
| DO NAWS (the client: WILL, and the window) | 3 | at most 16 |
| XDISPLOC or NEW-ENVIRON SEND (the client) | 6 | 6 + the application's own display or variables (escaped) |
| DO / DONT / WILL / WONT, DO TIMING-MARK | 3 | at most 3, and what the option does as it turns on (a SEND above) |

Any other input gets no reply, or one no larger than itself.

## Stack

`otelnet_available()` and the other decoding calls use at most this much stack before they
call the handler, the event (120 bytes on 32-bit targets) included; the handler and the
port's I/O run on top of it. Measured with GCC's `-fcallgraph-info=su` over every path, the
option code's included:

| Target | Built with | Bytes |
| --- | --- | --- |
| Pico W (Cortex-M0+) | Pico SDK Release (`-O3`) / `-Os` | 624 / 600 |
| Pico 2 W (Cortex-M33) | `-O3` | 640 |
| ESP32 (Xtensa LX6) | ESP-IDF's default (`-Og`) / `-Os` | 704 / 672 |

## Build and test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure

python tests/test_otelnet_core.py       # the Python twin (also under MicroPython)
python tests/test_otelnet_vectors.py
python tests/test_port_cpython.py       # the CPython port over loopback
micropython tests/test_port_mp.py       # the MicroPython port (unix port) over loopback
python -m pytest tests                  # all Python tests, with the C/Python table checks
```

The socket port's loopback test (`test_otelnet_socket`) runs with the C tests; the send
deadline case takes 5 s.

`CASES.md` lists every test case with the RFC section it checks.

## Layout

| Path | Contents |
| --- | --- |
| `src/` | The C library: `otelnet_opcodes`, `otelnet_core`, `otelnet_opt_*`, `otelnet_server`, `otelnet_client` (`otelnet.h` includes them all); the Arduino port |
| `ports/` | The socket port, the ESP-IDF component, the Pico W port |
| `cmake/` | `otelnet_sources.cmake`: the C sources, for every build that compiles them |
| `python/otelnet/` | The Python twin and the CPython port, with type stubs |
| `micropython/` | The MicroPython port |
| `examples/` | Servers, clients and COM-PORT bridges for every port ([examples/README.md](examples/README.md)) |
| `tests/` | C and Python tests; `tests/vectors/` holds the cases both run |

## Contributions

Contributions of all sizes are warmly welcome!. Please feel free to:

- Report issues using [the issue guide](docs/create_a_issue.md)
- Submit pull requests
- Improve documentation
- Suggest new features
- Start a discussion

Let's make the library better for everyone.

---

## License

MIT License — see ['LICENSE'](LICENSE) file and source file headers.

---

## Author

Muhammad Hassaan Shah

- GitHub: [@thesourcebuild](https://github.com/thesourcebuild)
- Project: [github.com/thesourcebuild/OpenTelnet](https://github.com/thesourcebuild/OpenTelnet)
