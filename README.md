# OpenTelnet

Telnet protocol library for servers and clients: RFC 854 with RFC 1143 negotiation and the standard options (NAWS, TTYPE, NEW-ENVIRON, LINEMODE, COM-PORT and more). Plain C99 with static memory, no 
heap and no recursion, plus a Python/MicroPython twin. Ports for windows / linux sockets, ESP-IDF, Pico W and Arduino.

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
- **RFC 1143 by default.** A subnegotiation is taken only for an option side that is on.
  `otelnet_set_sb_while_asked(t, true)` (Python `t.set_sb_while_asked(True)`) also takes
  one for a side we have asked for and are still waiting on, as BSD's telnet client does,
  for peers such as telnetlib3's server that send SEND without answering our WILL. The
  side's negotiation state doesn't change.
- **Text in and out.** `otelnet_write_text()` (Python `write_text()`) sends a C string's
  newline as CR LF, the Telnet end of line. `otelnet_set_text_input(t, true)` (Python
  `set_text_input(True)`) reads each end of line the peer sends (CR LF, CR NUL, a CR or a LF
  alone) as one LF, at once, with BINARY on or off, so a line editor needs no state of its
  own. Data that isn't text (a COM-PORT bridge, a terminal client's screen) stays byte for
  byte: `otelnet_write()`, and text input off, the default.
- **The MUD protocols.** MSSP (a server's status, for the crawlers of MUD listings), GMCP
  (`Package.Message <JSON>` both ways) and ZMP (commands with arguments both ways):
  `otelnet_opt_mssp`, `otelnet_opt_gmcp`, `otelnet_opt_zmp` (Python `opt_mssp`, `opt_gmcp`,
  `opt_zmp`). OpenTelnet frames and checks their messages; what they mean (GMCP's JSON,
  ZMP's zmp package) is the application's.
- **Not here:** TCP Urgent and the Synch (DM is a no-op), and GA, which OpenTelnet never
  sends.

## Ports

Each port gives a connection its I/O and adds what a program around it needs: listening,
accepting, connecting, and waiting for input. Receiving never waits; a send waits for room
but gives up once the whole call has taken 5 s, so a peer that stops reading ends its
session. Connections have no Nagle delay and have TCP keepalive (MicroPython, which can't
set it up, sends a Telnet NOP to a silent peer instead).

| Port | Files | Waiting | One session at a time |
| --- | --- | --- | --- |
| Sockets: POSIX, Winsock, ESP-IDF | `ports/socket/otelnet_socket.{c,h}` (CMake `otelnet_socket`; ESP-IDF component `ports/esp_idf/otelnet`) | `otelnet_socket_wait()`, `otelnet_socket_wait_any()` | `otelnet_socket_refuse_waiting()`, or the listen backlog |
| Pico W, Pico 2 W (lwIP raw) | `ports/pico_w/otelnet_pico_w.{c,h}` (CMake `otelnet_pico_w`) | the main loop polls, and calls `OTELNET_PICO_POLL()` on each pass (lwIP polled, or in the background) | `otelnet_pico_server_t`: a waiting client takes over when the session's client answers a probe with a reset |
| Arduino (ESP32, Pico W, UNO R4 WiFi) | `src/otelnet_arduino.{cpp,h}` | `loop()` polls | `otelnet_arduino_server_t`: a new client takes over once the session's client has gone |
| CPython | `python/otelnet/port_cpython.py` | `Connection.wait()`, `wait_any()` | `Listener.refuse_waiting()`, or the listen backlog |
| MicroPython | `micropython/otelnet_port_mp.py` | `Connection.wait()`, `wait_any()` | `Listener.refuse_waiting()` |

Many sessions at once: one connection object and one `otelnet_mem_t` per client, and one
loop over `wait_any()` with the listening socket in the same wait (the Pico W and Arduino
ports: each connection taken from the application's own accept code).

## Examples

A server and a client for every port, an RFC 2217 COM-PORT bridge for the ESP-IDF, Pico W
and Arduino boards, and a multi-session server for the desktop and CPython.
[examples/README.md](examples/README.md) says how to build, load and run each, from the
command line or in VS Code.

## Development setup

The Python tests and the interoperability checks use a few tools, pinned in
`requirements-dev.txt` (pytest, pyserial for its `rfc2217://` client, telnetlib3). They go in
a venv inside the repository, which git ignores. A venv only runs on the system that made
it, so a checkout shared by Windows and WSL has one of each:

```sh
# Windows (PowerShell or cmd)
python -m venv .venv
.venv\Scripts\python -m pip install -r requirements-dev.txt

# Linux and macOS
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements-dev.txt

# WSL, in a checkout Windows uses too
python3 -m venv .venv-wsl
.venv-wsl/bin/python -m pip install -r requirements-dev.txt
```

The interoperability checks also run inetutils' `telnet` and `telnetd`, the latter under
its `inetd` (Debian and Ubuntu: `apt install inetutils-telnet inetutils-telnetd
inetutils-inetd`). `inetd` is started by hand on a scratch port with
`telnetd -E /bin/cat`, so no login is involved, and stopped afterwards.

## Build and test

```sh
cmake --preset desktop                  # in build/desktop (CMakePresets.json, CMake 3.21+)
cmake --build --preset desktop
ctest --preset desktop

python tests/test_otelnet_core.py       # the Python twin (also under MicroPython)
python tests/test_otelnet_vectors.py
python tests/test_port_cpython.py       # the CPython port over loopback
micropython tests/test_port_mp.py       # the MicroPython port (unix port) over loopback
.venv/Scripts/python -m pytest tests    # all Python tests, with the C/Python table checks
                                        # (Linux, macOS, WSL: .venv/bin/python or .venv-wsl/bin/python)
```

The socket port's loopback test (`test_otelnet_socket`) runs with the C tests; the send
deadline case takes 5 s.

### Sanitizers and fuzzing

On Linux, macOS or WSL, the `sanitize` preset builds everything with AddressSanitizer and
UndefinedBehaviorSanitizer (GCC or Clang), and its tests stop at the first finding. The
`fuzz` preset (Clang, Linux or WSL) adds the decoder's fuzz target, `otelnet_fuzz_decoder`
(`tests/fuzz/fuzz_decoder.c`): any stream a peer sends, through a connection with every
option, in each role and reading mode, with a handler that sends, negotiates and ends from
inside events. Its seeds are the test vectors' streams.

```sh
cmake --preset sanitize && cmake --build --preset sanitize && ctest --preset sanitize

cmake --preset fuzz && cmake --build --preset fuzz && ctest --preset fuzz
build/fuzz/otelnet_fuzz_decoder -max_total_time=600 build/fuzz/new-inputs build/fuzz/fuzz-corpus
```

Every build runs the target without libFuzzer too: `test_otelnet_fuzz` replays the seeds and
3000 fixed random inputs through it, and runs an input file given to it again
(`test_otelnet_fuzz crash-<id>`, from libFuzzer or the CI's `fuzz-findings`).

## Install

The desktop build installs the two libraries (`otelnet`, `otelnet_socket`), their headers
(in `include/otelnet`), a CMake package and pkg-config files, and `otelnet_proxy`:

```sh
cmake --install build/desktop --prefix <folder>       # add --config Debug for Visual Studio
```

A CMake project then finds it with `find_package(OpenTelnet)` (give the folder in
`CMAKE_PREFIX_PATH`) and links `OpenTelnet::otelnet`, or `OpenTelnet::otelnet_socket` for the
socket port too. Without CMake, `pkg-config --cflags --libs otelnet-socket` (or `otelnet`)
gives the flags. Either way a program includes `"otelnet.h"`, as it does when it adds
OpenTelnet's folder with `add_subdirectory()`, which installs nothing (`OTELNET_INSTALL`
is off there).

## otelnet_proxy

A Telnet proxy that shows the traffic, for seeing how two Telnet implementations talk: the
client connects to the proxy, the proxy connects to the server, and every byte goes through
unchanged while each side's is printed, decoded:

```text
$ otelnet_proxy 2300 localhost 23
proxy: listening on port 2300, for localhost port 23
proxy: a client connected
proxy: connected to localhost port 23
server: DO NAWS
client: WILL NAWS
client: SB NAWS 80x24
server: SB TTYPE SEND
client: SB TTYPE IS "XTERM"
client: "ls\r\n"
```

It takes no part in the protocol, runs one session at a time (a client that comes meanwhile
is turned away), and listens on every IPv4 address of the machine. It is built with the
desktop build (`build/desktop/tools/proxy`), and installed with it.

The project builds the ESP-IDF and Pico W examples too, each platform from its own preset
([examples/README.md](examples/README.md)).

`CASES.md` lists every test case with the RFC section it checks.

## Layout

| Path | Contents |
| --- | --- |
| `src/` | The C library: `otelnet_opcodes`, `otelnet_core`, `otelnet_opt_*`, `otelnet_server`, `otelnet_client` (`otelnet.h` includes them all); the Arduino port |
| `ports/` | The socket port, the ESP-IDF component, the Pico W port |
| `cmake/` | `otelnet_sources.cmake`: the C sources and public headers, for every build that compiles them; the install's CMake package and pkg-config templates |
| `CMakePresets.json` | The project's builds: desktop, each ESP-IDF example, the Pico W examples per board |
| `python/otelnet/` | The Python twin and the CPython port, with type stubs |
| `micropython/` | The MicroPython port |
| `examples/` | Servers, clients and COM-PORT bridges for every port ([examples/README.md](examples/README.md)) |
| `tools/proxy/` | `otelnet_proxy`, a Telnet proxy that shows the traffic |
| `tests/` | C and Python tests; `tests/vectors/` holds the cases both run; `tests/fuzz/` the decoder's fuzz target |
| `scripts/` | `gen_version_header.py`: the version file written into the C header, `library.properties`, `library.json` and the Python package |

## References

| Document | Covers |
| --- | --- |
| [RFC 854](http://www.faqs.org/rfcs/rfc854.html) | Telnet Protocol Specification; [page 14](https://datatracker.ietf.org/doc/html/rfc854#page-14): the commands and their codes, SE (240) to IAC (255) |
| [RFC 855](http://www.faqs.org/rfcs/rfc855.html) | Telnet Option Specifications: negotiation and subnegotiation |
| [RFC 1091](http://www.faqs.org/rfcs/rfc1091.html) | Telnet Terminal-Type Option (TTYPE, 24) |
| [RFC 1143](http://www.faqs.org/rfcs/rfc1143.html) | The Q Method of Implementing TELNET Option Negotiation |
| [RFC 1408](http://www.faqs.org/rfcs/rfc1408.html) | Telnet Environment Option: the old ENVIRON (36) |
| [RFC 1572](http://www.faqs.org/rfcs/rfc1572.html) | Telnet Environment Option: NEW-ENVIRON (39) |
| [IANA Telnet Options](https://www.iana.org/assignments/telnet-options) | The registry of option codes, which `otelnet_opcodes` follows |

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
