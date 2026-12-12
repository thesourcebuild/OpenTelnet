# otelnet (Python)

The Python twin of OpenTelnet's C library: the Telnet protocol (RFC 854, RFC 1143) and its
options, for CPython and MicroPython, with the same behaviour, the same rules and the same
test cases as the C code. See the repository's README for the API and the rules.

```sh
pip install "git+https://github.com/thesourcebuild/OpenTelnet#subdirectory=python"
```

On a MicroPython board, copy `otelnet/*.py` (or their `.mpy` files from `mpy-cross`)
without `port_cpython.py`, plus `micropython/otelnet_port_mp.py`. The `.pyi` stubs and
`py.typed` are for CPython type checkers only.
