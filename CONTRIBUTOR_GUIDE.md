# Contributor Guide

Thanks for wanting to help. This is how the project is laid out and how we work on it. Keep to it and your pull request will go through quickly.

## Folders

```
contracts/   written first, code follows. Change a contract here before you change the code.
docs/        ARCHITECTURE.md, USAGE.md, ROADMAP.md
include/     one header per module
src/         one .c file per module
src/transports/   one file per protocol plus transport_factory.c
tests/       sample command files and test_runner.sh
tools/       helper scripts (mock_vyos.py is a fake router console)
```

## The contracts come first

Three files in `contracts/` describe what other code relies on:

i. `exit_codes.md` is the list of exit codes. It matches `include/tcmd.h`.
ii. `ipc_wire_format.md` is what the dispatcher and the worker send each other.
iii. `transport_contract.md` is what every protocol file must do.

If your change touches any of these, edit the contract in the same pull request and say why in the description.

## Naming

1. Files and folders are lowercase. Folders use hyphens, C files use underscores.
2. Functions and variables are snake_case and start with their module name when they are public, for example `queue_push`, `cli_parse`, `ipc_unix_listen_loop`.
3. Types end in `_t`, for example `cmd_item_t`, `transport_ops_t`.
4. Macros and constants are UPPER_SNAKE and start with `TCMD_`. Exit codes start with `TCMD_ERR_`.
5. Enum values are UPPER_SNAKE, for example `MODE_LISTEN`.
6. Private helpers are `static`.
7. Telnet specific constants start with `TEL_` and stay inside `telnet.c`.

## Code rules

1. C11 only, no extra libraries unless we agree on it first.
2. It must build with `-Wall -Wextra -Werror`. No warnings.
3. A failed command never stops a batch. Flag it and move on.
4. Free what you allocate. Every `malloc` has a matching `free` on every path.
5. Check return values of anything that can fail.

## Adding a new protocol

This is the main extension point, and you should not need to touch anything outside these steps.

1. Copy `src/transports/http.c` to `src/transports/yourproto.c` and rename the functions.
2. Fill in the four functions: connect, authenticate, execute_line, disconnect. Read `contracts/transport_contract.md` first.
3. Declare `yourproto_transport_ops` in `include/transport.h`.
4. Add it to the list in `src/transports/transport_factory.c`.
5. Add the file to `SRCS` in the `Makefile`.
6. Add a test in `tests/test_runner.sh`. If it needs a fake device, put it in `tools/`.

## Tests

```bash
make test
```

Every pull request should leave this green. If you fix a bug, add a test that fails without your fix. The Telnet tests use `tools/mock_vyos.py`, so you need python3 for those, everything else runs without it.

## Commits

Write the commit message as a plain sentence about what you did and why. No prefixes like feat: or fix:.

Good: `Fixed the summary count so flagged lines are not counted as clean`

Not good: `fix: summary`

## Pull requests

1. Keep one pull request to one thing.
2. Say what changed and how you tested it.
3. Update the README or docs if behaviour changed.
4. Add a line to `CHANGELOG.md`.
