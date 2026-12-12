# How to Create an Issue

Use GitHub Issues to report bugs, request features, or point out documentation problems.

## Table of Contents

- [Before You Open an Issue](#before-you-open-an-issue)
- [What to Include](#what-to-include)
- [Good Issue Reports](#good-issue-reports)
- [Where to Submit](#where-to-submit)

## Before You Open an Issue

- Search existing issues first.
- Check the latest `README.md`, `CASES.md` and `docs/` files.
- Try to reproduce the problem with the smallest possible example.

## What to Include

- A short, clear title.
- What you expected to happen.
- What actually happened.
- Exact steps to reproduce the issue.
- **Your platform** and **toolchain version**.
- Which part you use: the C library or the Python twin (CPython or MicroPython), and which
  port (sockets, ESP-IDF, Pico W, Arduino).
- **The other end of the connection**: the Telnet client or server and its version (for
  example PuTTY 0.81, inetutils telnet, pyserial's RFC 2217 client).
- The bytes exchanged, as a hex dump or a network capture, and any `OTELNET_EV_WARNING`
  events your handler received: they name what OpenTelnet dropped and why.
- Relevant logs, compiler output, or screenshots.

## Good Issue Reports

- Keep the report focused on one problem.
- Include code snippets only when they help reproduce the issue.
- If the issue is platform-specific, mention the target board, OS, and build system.
- For a protocol question, name the RFC section you expect OpenTelnet to follow.

## Where to Submit

Open a new issue on the OpenTelnet GitHub repository:

https://github.com/thesourcebuild/OpenTelnet/issues
