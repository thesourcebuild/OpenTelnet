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

Version 0.1.0, in development. Done, in C and Python: the codes (every IANA option), the
core, the server and client roles, and the options BINARY, ECHO, SGA, STATUS, TIMING-MARK,
TTYPE, EOR, NAWS, TSPEED, LFLOW, LINEMODE, XDISPLOC, NEW-ENVIRON, the old ENVIRON (with
RFC 1571's rules for peers that swap VAR and VALUE), CHARSET and COM-PORT. Next: the ports,
the examples.

## Build and test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure

python tests/test_otelnet_core.py       # the Python twin (also under MicroPython)
python tests/test_otelnet_vectors.py
python -m pytest tests                  # all Python tests, with the C/Python table checks
```

`CASES.md` lists every test case with the RFC section it checks.

## Layout

| Path | Contents |
| --- | --- |
| `src/` | The C library: `otelnet_opcodes`, `otelnet_core`, `otelnet_opt_*`, `otelnet_server`, `otelnet_client` (`otelnet.h` includes them all) |
| `python/otelnet/` | The Python twin, with type stubs |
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
