#!/usr/bin/env bash
# Creates the labels, milestones and issues for t-cmd from docs/ROADMAP.md.
# Safe to run again: it skips anything that already exists.
# Needs the GitHub CLI (gh) and a login (gh auth login).

REPO="osvald-27/t-cmd"

if ! command -v gh >/dev/null 2>&1; then
    echo "gh is not installed. Run: sudo apt install gh"
    exit 1
fi
if ! gh auth status >/dev/null 2>&1; then
    echo "You are not logged in to GitHub. Run: gh auth login"
    exit 1
fi

echo "Working on $REPO"

# ---------- labels ----------
echo
echo "Labels"
make_label() {
    gh label create "$1" --repo "$REPO" --color "$2" --description "$3" --force >/dev/null \
        && echo "  ok: $1"
}
make_label "transport"    "1d76db" "Work on a protocol: telnet, http, https, ssh"
make_label "local-mode"   "0e8a16" "Terminal to terminal mode (listen and dispatch)"
make_label "cli"          "5319e7" "Command line flags and parsing"
make_label "tests"        "fbca04" "Tests and test tools"
make_label "needs-design" "d93f0b" "Talk about the approach on the issue before writing code"
make_label "blocked"      "b60205" "Waiting on another issue"

# ---------- milestones ----------
echo
echo "Milestones"
EXISTING_MILESTONES="$(gh api "repos/$REPO/milestones?state=all" --jq '.[].title' 2>/dev/null)"
make_milestone() {
    if grep -Fxq -- "$1" <<<"$EXISTING_MILESTONES"; then
        echo "  already there: $1"
        return
    fi
    gh api "repos/$REPO/milestones" -f title="$1" -f state="open" -f description="$2" >/dev/null \
        && echo "  ok: $1"
}
make_milestone "v1.1"  "The next release. http and https transports, per command timeouts, the single dash ip flag, and the Telnet split sequence fix."
make_milestone "Later" "Ideas we want but have not planned yet. Pick one up and we will schedule it."

# ---------- issues ----------
echo
echo "Issues"
EXISTING_ISSUES="$(gh issue list --repo "$REPO" --state all --limit 300 --json title --jq '.[].title' 2>/dev/null)"

# make_issue "title" "label,label" "milestone or empty"   (body comes from stdin)
# Prints the new issue URL on stdout, everything else goes to stderr.
make_issue() {
    local title="$1" labels="$2" milestone="$3"
    local body
    body="$(cat)"
    if grep -Fxq -- "$title" <<<"$EXISTING_ISSUES"; then
        echo "  already there: $title" >&2
        return 0
    fi
    local args=(--repo "$REPO" --title "$title" --body "$body" --label "$labels")
    [ -n "$milestone" ] && args+=(--milestone "$milestone")
    local url
    url="$(gh issue create "${args[@]}")" || { echo "  FAILED: $title" >&2; return 0; }
    echo "  ok: $title" >&2
    echo "$url"
}

# ============================== v1.1 ==============================

HTTP_URL=$(make_issue "Build the http transport" "enhancement,transport,help wanted" "v1.1" <<'BODY'
## What this is

Right now `-p http` is registered but it only prints "not built yet" and exits with code 7. This issue is about making it real, so t-cmd can send commands to a device over plain HTTP/1.1.

## Why it matters

Some devices and lab tools take commands over a web API instead of a console. The transport layer was built so this can be added without touching the parser, the queue or the CLI. This issue proves that it works.

## What to do

- [ ] Open a TCP connection in `connect` (resolve the host, set TCP_NODELAY, same idea as `telnet.c`)
- [ ] Decide the request format and write it in `contracts/transport_contract.md` before coding. Two options: our own generic endpoint (a POST to `/api/v1/exec` with the command in the body), or the VyOS HTTP API shape. Say which one you pick and why in the issue comments.
- [ ] `authenticate`: use the `-w` value as the API key or token, and send it as a header. If the device needs no auth, do nothing and return TCMD_OK.
- [ ] `execute_line`: build the POST, send it, read the status line and headers, then read the body (handle Content-Length, and chunked if the device uses it)
- [ ] Set `had_error` from the response: a 2xx status with a normal body is clean, a 4xx or 5xx status or an error text in the body is flagged. Still return TCMD_OK when the line ran, so the batch carries on.
- [ ] Do the pacing pause (`ctx->delay_ms`) inside `execute_line`
- [ ] `disconnect` must be safe after a failed connect

## Where to look

- `src/transports/http.c` is the stub to fill in
- `src/transports/telnet.c` has working helpers for sockets, sending all bytes and polling with a timeout. If you need the same helpers in both files, move them to a shared `src/transports/net_util.c` and add it to `SRCS` in the Makefile.
- `contracts/transport_contract.md` has the rules every transport must follow

## Done when

- `t-cmd tests/sample_vyos.txt -n 8080 -p http` talks to a test server and prints one result per line
- A line the server answers with an error status is flagged, and the lines after it still run
- The summary at the end shows the right Clean and Flagged counts
- The stub test in `tests/test_runner.sh` that expects code 7 for http is replaced by a real test

## How to test

Write a tiny fake server in `tools/mock_http.py`, the same way `tools/mock_vyos.py` fakes a Telnet console. Make it return 200 for normal commands and 400 for any command containing the word "bogus". Start it in `tests/test_runner.sh` and check the summary.

## Heads up

- Do not add a library. Plain sockets are enough for HTTP.
- A command with quotes or special characters in it must arrive intact in the body.
- The https issue builds on this one, so keep the request and response code easy to reuse.
BODY
)

HTTPS_URL=$(make_issue "Build the https transport with TLS" "enhancement,transport,needs-design,blocked" "v1.1" <<'BODY'
## What this is

`-p https` is a stub today and exits with code 7. This issue is about adding TLS so t-cmd can reach the VyOS HTTPS API and anything else that only speaks https.

## Why it matters

Most real devices only expose their API over https. Without this, the http transport is only useful in a lab.

## Please talk first

This one needs a decision before code, because the project is "no extra libraries" so far. Comment on the issue with your plan for these:

1. Which TLS library: OpenSSL or mbedTLS. OpenSSL is on almost every Linux box. mbedTLS is smaller.
2. How it is built. Suggestion: an optional build flag such as `make TLS=1`. Without the flag, https stays a stub and exits with code 7, so people who do not need it need no extra packages.
3. Certificates. VyOS ships a self signed certificate. By default we should verify the certificate. For lab use, add a flag (for example `-k` or `--insecure`) that skips verification, and print a clear warning when it is used.

## What to do

- [ ] Agree the plan above in the comments
- [ ] Reuse the request and response code from the http transport instead of copying it
- [ ] `connect`: TCP connect, then the TLS handshake, verify the certificate unless the insecure flag is set
- [ ] `execute_line` and `authenticate` behave exactly like the http transport
- [ ] `disconnect` closes the TLS session and the socket, and is safe after a failed connect
- [ ] Add the new flag to `cli.c`, the usage text and the README
- [ ] If a new exit code is needed (for example a certificate failure), add it to both `include/tcmd.h` and `contracts/exit_codes.md`

## Where to look

- `src/transports/https.c` is the stub
- `src/transports/http.c` once the http issue is done
- `Makefile` for the optional build flag

## Done when

- With TLS built in, `t-cmd file.txt -n 8443 -p https` runs a batch against a test server
- A bad or self signed certificate is refused unless the insecure flag is given
- Without TLS built in, https still exits with code 7 and says why
- There is a test using a self signed certificate generated by the test runner

## Heads up

This is blocked until the http transport is merged. Do not start the code before then, but the design talk can start now.
BODY
)

if [ -n "$HTTP_URL" ] && [ -n "$HTTPS_URL" ]; then
    gh issue comment "$HTTPS_URL" --repo "$REPO" \
        --body "This one waits for the http transport: $HTTP_URL. The design talk can start now, the code cannot." >/dev/null
fi

make_issue "Per command timeouts" "enhancement,cli" "v1.1" <<'BODY' >/dev/null
## What this is

Today the Telnet transport waits 1500 ms for an answer, and 5000 ms for lines that start with `commit` or `save`. Those numbers are written straight into `telnet.c`. Some commands need much longer (a big commit, a firmware command, a long ping) and some could use much less. We want to set the wait from outside.

## Why it matters

If a command takes longer than the wait, its output gets cut off and then shows up in the middle of the next line's output. That is confusing and it can make the next line look like it failed.

## What to do

- [ ] Add a flag `-t, --timeout <ms>` that sets the default wait for every line. Validate it like `-d` (a number, 0 or more, not crazy large).
- [ ] Put the value in `tcmd_config_t` and `transport_ctx_t`
- [ ] In `telnet.c`, replace the hard coded 1500 and 5000 with the value from `ctx`. Keep a longer default for commit and save unless the user sets the flag.
- [ ] Phase two, once the flag works: let one line have its own wait. Suggest a prefix inside the command file, for example `@timeout=20000 commit`. Pick a syntax that cannot clash with # comments and write it in the README.
- [ ] Local mode too: if a command runs longer than the timeout, stop it (SIGTERM, then SIGKILL after a short grace period) and flag the line instead of hanging the whole batch. Exit code 124 is a good fit for "timed out".

## Where to look

- `src/transports/telnet.c`, the `wait_ms` line in `telnet_execute_line`
- `src/cli.c` for the flag
- `include/cli.h` and `include/transport.h` for the config and context structs
- `src/worker.c`, `run_shell_command` for the local mode part

## Done when

- `t-cmd file.txt -n 5006 -t 8000` waits up to 8 seconds per line
- A command that outruns the timeout is flagged, and the batch carries on
- The README and the usage text explain the flag

## How to test

Teach `tools/mock_vyos.py` a command like `slow` that waits 3 seconds before it answers. Run it once with a short timeout (it must be flagged) and once with a long one (it must be clean).

## Heads up

The wait is "how long to wait for output to start", and after that t-cmd stops when the device goes quiet. Do not turn it into a fixed sleep, or every command gets slower.
BODY

make_issue "Accept -ip with a single dash" "enhancement,cli,good first issue" "v1.1" <<'BODY' >/dev/null
## What this is

People will type `-ip 10.0.0.1` out of habit. It does not work the way they expect. `getopt_long` only knows `--ip` (long) and `-i` (short), so `-ip` is read as `-i` with the value `p`. t-cmd then tries to connect to a host called "p".

## Why it matters

That is a confusing mistake: no error about the flag, just a connection failure to a strange host name.

## What to do

- [ ] Before the `getopt_long` loop in `cli_parse`, walk through `argv`. If an argument is exactly `-ip`, replace it with `--ip`.
- [ ] Only replace an exact match. Do not touch things like `-vi` or `-ipv4`.
- [ ] Do not replace it when it is the value of another flag (for example `-u -ip`). Skip the argument that follows any flag that takes a value.
- [ ] Mention the single dash form in the usage text and the README
- [ ] Remove the matching line from `docs/ROADMAP.md` when it is done

## Where to look

`src/cli.c`, the start of `cli_parse`. `argv` is an array of pointers, so you can point an entry at a string literal.

## Done when

- `t-cmd file.txt -ip 192.168.1.10` works exactly like `--ip 192.168.1.10`
- `t-cmd file.txt -i 192.168.1.10` and `--ip` still work
- A test in `tests/test_runner.sh` covers it. The mock server on 127.0.0.1 is enough: `-ip 127.0.0.1 -n 15023`.

## Heads up

This is small and a nice first contribution. Comment here and say you are taking it.
BODY

make_issue "Telnet: control sequences split across two network reads are lost" "bug,transport" "v1.1" <<'BODY' >/dev/null
## What this is

A Telnet control sequence is 2 or 3 bytes (for example IAC DO ECHO). TCP can deliver those bytes in two separate reads. Our filter in `telnet.c` looks at each read on its own, so a sequence cut in half is dropped or misread. A stray control byte can then end up in the command output, or an option offer goes unanswered.

## How to see it

It is rare on a local GNS3 console, but it can happen on slower links. To force it, make the mock server send the first byte of a sequence, wait a moment, and send the rest.

## What to do

- [ ] Make `filter_iac_bytes` report how many bytes at the end of the input it could not finish (an IAC with nothing after it, or a WILL, WONT, DO or DONT with no option byte)
- [ ] Keep those leftover bytes and put them in front of the next read. A small buffer in `read_until_idle_or_prompt` is enough, or use `ctx->proto_data` if it has to survive between calls.
- [ ] Do the same for a subnegotiation (SB ... IAC SE) that is cut off
- [ ] Make sure leftover bytes are not lost when a read ends and the next function call starts

## Where to look

- `src/transports/telnet.c`: `filter_iac_bytes` and `read_until_idle_or_prompt`
- `tools/mock_vyos.py` to build the split send

## Done when

- A test sends an IAC sequence in two pieces and the output has no stray control bytes
- The option offer is still answered with the right refusal
- Normal runs behave exactly as before and the existing tests pass

## Heads up

Be careful with 0xFF in real output. IAC IAC means one literal 0xFF byte, and that must still come through as one byte.
BODY

# ============================== Later ==============================

make_issue "Keep one shell alive in local mode so cd and export carry over" "enhancement,local-mode,needs-design" "Later" <<'BODY' >/dev/null
## What this is

In local mode every line runs in a fresh `<shell> -c "<line>"`. So this file does not do what it looks like::

cd /tmp
ls
export NAME=test
echo $NAME
The `ls` still runs in the old folder and `$NAME` is empty. People expect a file of commands to behave like typing them in one shell.

## Why it matters

It is the biggest surprise in local mode. The README already warns about it, which tells us it is worth fixing.

## Please talk first

There are a few ways and each has trade offs. Comment with the one you want to try.

1. One shell process for the whole batch. We write each line to its stdin and read the output back. After each line we send a marker that prints the exit code, for example `printf '\036RC:%d\n' $?`, and we read until we see it. Works in bash, zsh and sh because `$?` is standard.
2. A pseudo terminal (PTY) around one shell. More faithful (programs think they have a terminal) but harder: the terminal echoes things back and mixes in control characters.
3. Keep the current model and add a flag to turn the new one on. Probably the safest way to ship it.

Honest limit to keep in mind: we cannot type into the other terminal's own shell. Modern Linux blocks that on purpose. So the batch runs in a child shell that t-cmd starts, using the same shell program as the listener terminal.

## What to do

- [ ] Agree the approach in the comments
- [ ] Keep the exit code of each line, so the Succeeded and Failed counts stay right
- [ ] Keep stderr and stdout merged, like today
- [ ] Handle a line that reads stdin, so it cannot eat the next command
- [ ] Handle a line that runs `exit`. The shell dies, so start a new one and flag the line.
- [ ] Update the wire format in `contracts/ipc_wire_format.md` only if the protocol changes
- [ ] Update the "known limits" in `docs/ARCHITECTURE.md` and the README

## Where to look

`src/worker.c`: `run_shell_command` and `local_worker_thread`.

## Done when

The example above prints the right folder listing and `test`, the per line exit codes are still right, and a failing line does not stop the batch.
BODY

make_issue "Add a stop on first error switch" "enhancement,cli" "Later" <<'BODY' >/dev/null
## What this is

t-cmd never stops on a failed line, and that is the right default for the lab work it was built for. Sometimes you want the opposite: if line 3 fails, do not run lines 4 to 80. Add an opt in switch for that.

## What to do

- [ ] Add `-s, --stop-on-error` in `cli.c`, the usage text and the README
- [ ] Add a bool to `tcmd_config_t`
- [ ] Local mode: stop the loop in `local_worker_thread` after the first failed line. The dispatcher sends the flag to the worker, so this needs a small change to the wire format. Write it in `contracts/ipc_wire_format.md` first. A header line before the commands, such as `OPT\tstop_on_error`, keeps old behaviour for anyone who does not use it.
- [ ] Network mode: stop the loop in `worker_execute_network`, disconnect cleanly
- [ ] The summary shows how many lines were skipped, for example `Skipped: 77`
- [ ] Exit code stays 1 when the batch stopped on an error

## Where to look

`src/worker.c` (both loops), `src/ipc_unix.c` (protocol), `src/cli.c`.

## Done when

- Without the switch, nothing changes
- With the switch, the first failure ends the batch, the summary says how many were skipped, and the exit code is 1
- There are tests for local and for Telnet (use the mock console)

## Heads up

Keep the old worker and the new dispatcher compatible where you can. If both sides are the same version it does not matter, but people run old listeners for a long time.
BODY

make_issue "Add an SSH transport" "enhancement,transport,needs-design" "Later" <<'BODY' >/dev/null
## What this is

A lot of real routers and servers only take SSH now. Telnet is fine for GNS3 consoles but nobody should use it on a real network.

## Please talk first

1. Library or the system ssh program. Using libssh2 or libssh means a new dependency. Starting `ssh` as a child process and talking through a pipe means no dependency but less control. Pick one and explain why. An optional build flag (like `make SSH=1`) would keep the default build library free.
2. Login. Key based login is the normal case. Password login is needed for labs. How do we read keys, and how do we deal with the password flag `-w`?
3. Host keys. We must not silently accept unknown hosts. Decide how it is checked and add a flag to relax it for labs, with a warning.
4. Interactive shell vs one command per connection. Network devices need an interactive shell (with a terminal) so config mode works across lines, the same way Telnet does today.

## What to do

- [ ] Agree the plan in the comments
- [ ] Add `src/transports/ssh.c`, following `contracts/transport_contract.md`
- [ ] Declare it in `include/transport.h` and register it in `transport_factory.c`
- [ ] Add it to `SRCS` in the Makefile (or behind the build flag)
- [ ] Default port 22 when only `--ip` is given (that rule lives in `cli.c`)
- [ ] Re-use the prompt detection and error pattern checks from the Telnet transport instead of copying them. Move them to a shared file.
- [ ] Add a test with a local sshd or a mock, or document clearly how to run it by hand if that is not possible in CI

## Done when

`t-cmd file.txt --ip 192.168.1.10 -p ssh -u admin` runs a batch, flags bad lines, and keeps going after them.
BODY

make_issue "Load error patterns from a file so other devices work without recompiling" "enhancement,transport" "Later" <<'BODY' >/dev/null
## What this is

The words that mark a line as failed (Invalid command, Commit failed, Syntax error and so on) are a list inside `detect_cli_error` in `telnet.c`. That list is tuned for VyOS. A Cisco IOS router says things like `% Invalid input detected`, and a Juniper box says something else again. To support them today you have to edit C code and rebuild.

## What to do

- [ ] Add a flag `-e, --errors <file>` that loads patterns from a text file, one per line. Blank lines and lines starting with # are skipped (same rules as command files, so you can reuse the loader in `queue.c`).
- [ ] Plain text match, case sensitive, same as today. Say so in the README.
- [ ] When the flag is not given, use the built in VyOS list, so nothing changes for current users
- [ ] Pass the list to the transport through `transport_ctx_t`
- [ ] Ship examples in a new `patterns/` folder: `vyos.txt`, `cisco_ios.txt` (for example `% Invalid input detected`, `% Incomplete command`, `% Ambiguous command`), and ask the community to add more
- [ ] Mention the folder in the README and `CONTRIBUTOR_GUIDE.md`

## Where to look

`src/transports/telnet.c` (`detect_cli_error`), `src/cli.c`, `include/transport.h`.

## Done when

- `-e patterns/cisco_ios.txt` flags an IOS style error that the built in list would miss
- Without the flag, behaviour is exactly the same as before
- A test uses the mock console with a made up error text and a small patterns file

## Heads up

Do not read the file for every line. Load it once at start up and free it at the end.
BODY

# ===================== Good first issues, no milestone =====================

make_issue "Add a version flag (-V)" "enhancement,cli,good first issue,help wanted" "" <<'BODY' >/dev/null
## What this is

`TCMD_VERSION` is defined in `include/tcmd.h` and shows up in the help text, but there is no way to just ask for the version. Add `-V, --version`.

## What to do

- [ ] Add `{"version", no_argument, NULL, 'V'}` to the long options and `V` to the short option string in `src/cli.c`
- [ ] Add a case that prints `t-cmd <version>` and exits with 0
- [ ] Add the flag to the usage text
- [ ] A test in `tests/test_runner.sh` checks the output starts with `t-cmd` and the exit code is 0

## Done when

`t-cmd -V` and `t-cmd --version` print the version and exit with 0.

## Heads up

Capital V on purpose. Small v is already verbose. Good first issue, comment here to claim it.
BODY

make_issue "Write a man page for t-cmd" "documentation,good first issue,help wanted" "" <<'BODY' >/dev/null
## What this is

`man t-cmd` does not exist yet. People look there first.

## What to do

- [ ] Write `man/t-cmd.1` (plain roff, or markdown converted with pandoc if you prefer, but commit the finished `.1` file)
- [ ] Sections: NAME, SYNOPSIS, DESCRIPTION, OPTIONS, EXIT STATUS, EXAMPLES, FILES, SEE ALSO
- [ ] Take the options from the usage text in `src/cli.c` and the exit codes from `contracts/exit_codes.md`. Do not invent anything that is not in the code.
- [ ] Mention the socket file `/tmp/t-cmd-<uid>.sock` in FILES
- [ ] Add install and uninstall lines to the `Makefile` (target folder `/usr/local/share/man/man1`)
- [ ] Check it renders: `man ./man/t-cmd.1`

## Done when

After `sudo make install`, `man t-cmd` shows the page, and `sudo make uninstall` removes it.

## Heads up

Keep it in step with the README. If you add a flag later, the man page needs the line too.
BODY

make_issue "Add bash and zsh tab completion" "enhancement,good first issue,help wanted" "" <<'BODY' >/dev/null
## What this is

Typing `t-cmd --li` and pressing Tab should finish to `--listen`. Add completion scripts for bash and zsh.

## What to do

- [ ] Create `completions/t-cmd.bash` and `completions/_t-cmd` (zsh)
- [ ] Complete all long and short flags from the usage text in `src/cli.c`
- [ ] For `-p` and `--prot`, offer `telnet`, `http` and `https`
- [ ] For the first argument, offer file names
- [ ] Add install and uninstall lines to the `Makefile`. Usual places: `/usr/share/bash-completion/completions/t-cmd` and `/usr/local/share/zsh/site-functions/_t-cmd`
- [ ] Say how to turn it on in the README

## Done when

Tab completion works in a fresh bash and a fresh zsh after install, and uninstall removes the files.

## Heads up

When the flags change, the scripts must change too. Add that to the pull request checklist once this is merged.
BODY

echo
echo "Done. See them with: gh issue list --repo $REPO"
