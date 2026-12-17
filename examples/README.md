# OpenTelnet examples

Three programs, on every platform OpenTelnet has a port for:

- **Server**: a line echo with every option a terminal reports. `info` shows the client what
  its terminal told the server (window, terminal type, speed, X display, character set, line
  mode, environment); `quit` ends. Every event is logged on the console.
- **Client**: a Telnet client on a console. Keys go to the server one at a time, or a line at a
  time in line mode (edited locally). Ctrl-] opens a `telnet>` prompt (`help` lists its
  commands: AYT, IP, BRK, TIMING-MARK, STATUS, the COM-PORT settings, `quit`).
- **COM-PORT bridge** (boards): an RFC 2217 access server on the board's UART, for
  pyserial's `rfc2217://` or the example clients with `-c`, and for a plain Telnet client
  (PuTTY: Telnet, port 2217) at the UART's current settings.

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

OpenTelnet's CMake project builds the C examples of every platform, one platform per build
directory; `CMakePresets.json` names each build (`build/<preset>`).

**Desktop** (`OTELNET_BUILD_EXAMPLES`, on by default):

```sh
cmake --preset desktop && cmake --build --preset desktop
build/desktop/examples/desktop/otelnet_example_server [port]  # 2323 by default
build/desktop/examples/desktop/otelnet_example_client host [port] [-a] [-c] [-v]
```

(With Visual Studio's generator, the programs are in `Debug/` below that folder.)

**CPython**: `python examples/cpython/server.py [port]`, `client.py host [port] [-a] [-c] [-v]`.

The clients' `-c` offers COM-PORT, `-v` shows every event, and `-a` takes a subnegotiation
for an option offered but not yet agreed, as BSD telnet does (`otelnet_set_sb_while_asked()`):
for servers that send SEND without answering the client's WILL, such as telnetlib3's.

**Boards** need your WiFi network: copy `wifi_credentials.example.h` (MicroPython:
`wifi_credentials.example.py`) to `wifi_credentials.h` next to it and set it there. That file
is ignored by git. The clients connect to the host set at the top of their source (it is not
a credential), where `CLIENT_SB_WHILE_ASKED` (MicroPython: `SB_WHILE_ASKED`) is `-a`.

- **ESP-IDF**, in ESP-IDF's environment (target `esp32` unless `idf.py set-target` sets
  another): in OpenTelnet's folder with the example's preset (ESP-IDF 6), as in
  `idf.py --preset esp-idf-server build flash monitor` (or `esp-idf-client`,
  `esp-idf-comport-bridge`; each has its `sdkconfig` in its build directory), or
  `idf.py build flash monitor` in the example's folder (ESP-IDF 5 or 6).
- **Pico W**: in OpenTelnet's folder, `cmake --preset pico-w && cmake --build --preset pico-w`
  (`pico2-w` for the Pico 2 W) builds the three examples, with the Pico SDK of `PICO_SDK_PATH`
  (its toolchain: `PICO_TOOLCHAIN_PATH`, or `arm-none-eabi-gcc` on the PATH), or else the SDK
  and toolchain the Raspberry Pi Pico VS Code extension installs. Building
  `otelnet_<example>_load` (`cmake --build --preset pico-w --target otelnet_server_load`, or
  that build target in CMake Tools) loads the example onto the board with picotool and starts
  it: the board in BOOTSEL mode (hold BOOTSEL while plugging it in), or running one of these
  examples. Or copy `build/pico-w/examples/pico/<example>/otelnet_<example>.uf2` to the
  board in BOOTSEL mode. Each example's folder builds on its own too, with the Pico SDK
  (`-DPICO_BOARD=pico2_w` for the Pico 2 W).

  lwIP and the WiFi driver run from the main loop by default: the examples link
  `pico_cyw43_arch_lwip_poll`, and each main loop calls `OTELNET_PICO_POLL()`
  (`ports/pico_w/otelnet_pico_w.h`) on each pass, so all the work is done in order on one
  thread, and a pass that blocks holds up the network. The `pico-w-background` and
  `pico2-w-background` presets (or `-DOTELNET_PICO_POLL=OFF`, in a build directory of its
  own) link `pico_cyw43_arch_lwip_threadsafe_background` instead: lwIP runs in the background,
  whatever the main loop does, and `OTELNET_PICO_POLL()` does nothing. The code is the same
  for both.
- **Arduino**: install OpenTelnet as a library, open the sketch, set the board.
- **MicroPython**: copy the `otelnet` package (`python/otelnet/*.py` without
  `port_cpython.py`), `micropython/otelnet_port_mp.py`, `examples/python/example_*.py`, this
  folder's `example_wifi.py`, `wifi_credentials.py` and the example (as `main.py` to run it at
  boot).

Then `telnet <address> 2323`, or for a bridge `rfc2217://<address>:2217` (pyserial:
`serial.serial_for_url("rfc2217://<address>:2217")`), or `telnet <address> 2217` for the serial
line at its current settings.

### In VS Code

- **Desktop**, with CMake Tools: open OpenTelnet's folder and pick the *Desktop* preset.
- **ESP-IDF**, with Espressif's extension: open OpenTelnet's folder. The extension lists the
  presets as its project configurations: *ESP-IDF: Select Project Configuration* picks one of
  the ESP-IDF examples (*ESP-IDF: server*, *client*, *COM-PORT bridge*; the other presets stop
  the build with a message). Build, Flash, Monitor, Set Espressif Device Target and the SDK
  Configuration Editor then work on that example. The configuration reaches `idf.py` from
  ESP-IDF 6.0 on; with ESP-IDF 5, open the example's folder instead.
- **Pico W**, with Raspberry Pi's extension: it works on one project per folder, so open the
  example's folder (`examples/pico/server`, ...) and run *Raspberry Pi Pico: Import Pico
  Project* once. That adds the folder's `.vscode` (ignored by git); its `CMakeLists.txt`
  already has the extension's lines, which name the SDK, toolchain and picotool versions it
  installs. *Switch Board* chooses `pico_w` or `pico2_w`.

## The COM-PORT bridge

The bridge puts a board's serial port on the network, one client at a time. At startup it
prints its address, how to connect, the pins and the serial settings on its console (USB
serial, or the ESP-IDF monitor).

| Board | TX | RX |
| --- | --- | --- |
| Pico W, Pico 2 W (Pico SDK) | GP4 (pin 6) | GP5 (pin 7) |
| ESP32 (ESP-IDF, `bridge_config.h`) | GPIO17 | GPIO16 |
| ESP32 (Arduino) | 17 | 16 |
| Pico W (Arduino, arduino-pico) | GP0 (pin 1) | GP1 (pin 2) |
| UNO R4 WiFi (Arduino) | D1 | D0 |

Cross the lines to your device (the board's TX to its RX, RX to its TX), join the grounds,
and keep to 3.3 V logic. The serial port starts at 115200 8N1.

- **A plain Telnet client** works at the serial port's settings: in PuTTY, choose *Telnet*,
  the board's address and port 2217; or `telnet <address> 2217`. The bridge asks for
  character mode and BINARY, so PuTTY doesn't echo locally: what you type shows only if
  the device echoes it.
- **An RFC 2217 client** sets the serial port too: `python -m serial.tools.miniterm
  rfc2217://<address>:2217 9600`, or `serial.serial_for_url("rfc2217://<address>:2217")`
  in pyserial.
- **Loopback test**: join the board's TX and RX (on the Pico W, pins 6 and 7), connect, and
  what you type comes back.

The console then says who connected and which kind of client it is (plain Telnet, at the
settings it finds, or RFC 2217, which sets them), each setting the client changes, and when
the client leaves, what passed each way (`Client gone: 12 bytes to the serial port, 340 from
it`). A second client that comes while a session runs is told `Busy: another client has the
serial port` before its connection closes. On the Pico W the LED is off while it joins the
network, on once the bridge listens, and blinks with the traffic.

## One session at a time

The single-session servers differ in what they do with a second client, as their ports do:

| Platform | A client that comes while a session runs |
| --- | --- |
| Desktop, CPython | waits in the listen backlog |
| ESP-IDF, MicroPython | is turned away at once |
| Pico W | waits while the session's client is probed; takes over if that one answers with a reset (it dropped the connection), is turned away after 2 s otherwise |
| Arduino | takes over once the session's client has gone, is turned away while it is there |
