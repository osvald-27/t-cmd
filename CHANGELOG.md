# Changelog

## Unreleased

- Man page `man/t-cmd.1`, installed and removed by `make install` /
  `make uninstall`.

## 1.0.0

First release.

1. Local terminal to terminal mode over a UNIX socket (listen and dispatch).
2. Telnet transport with IAC handling, auto login, pacing and error flagging, tested against a fake VyOS console.
3. The ip flag next to the net flag, so a host and a port can be given separately.
4. http and https registered as stubs that exit with code 7.
5. Refuses to start a second local worker instead of silently taking over the socket of the first.
6. Integration tests and the mock VyOS console in tools.
