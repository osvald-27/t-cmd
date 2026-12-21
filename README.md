# t-cmd

t-cmd runs a list of commands from a text file, one line at a time, and never stops because one line failed.

I built it for two jobs I kept doing by hand:

1. Sending a batch of commands from one terminal to another terminal (zsh to bash, zsh to zsh) without copy pasting.
2. Pushing a config file into a router console over Telnet (VyOS in GNS3, for example) without flooding it and losing characters.

It is plain C11, no libraries beyond what Linux already has. It is built and tested on Kali Linux.

## Build and install

```bash
make
make test
sudo make install
t-cmd --version
```
`make` compiles into `build/`. If you are testing changes and want to throw away the local build files, run `make clean`. 
Once you are happy with a build—or after pulling new changes—run `sudo make install` to install or update the system-wide `t-cmd` binary.
`make debug` builds with symbols and no optimisation. `sudo make uninstall` removes it again.

Tab completion for bash and zsh ships in `completions/`. `sudo make install` puts it in place, and `sudo make uninstall` removes it with the binary.

## How to use it

### 1. Terminal to terminal

In the terminal that should run the commands:

```bash
t-cmd --listen
```

It prints the socket it is waiting on and sits there. Press Ctrl+C to stop it. The socket file is removed when it stops.

In any other terminal:

```bash
t-cmd path/to/commands.txt
```

The commands run in the first terminal, in the shell that terminal uses. You see the output in both terminals. When it finishes you get a summary, and t-cmd exits with 0 if every line worked or 1 if at least one failed.

### 2. Network devices

```bash
t-cmd commands.txt -n 5006 -p telnet
t-cmd commands.txt -n 192.168.1.10:23
t-cmd commands.txt --ip 192.168.1.10 -n 5006
t-cmd commands.txt --ip 192.168.1.10
```

A port alone means 127.0.0.1, which is what GNS3 console ports use. An IP alone uses the normal port for the protocol (23 for telnet, 80 for http, 443 for https). Telnet is the default protocol.

`-ip 192.168.1.10` with a single dash works the same as `--ip 192.168.1.10`, and so does `-i 192.168.1.10`.

If the console asks for a login, t-cmd logs in with vyos and vyos. Change that with `-u` and `-w`.

Lines are sent with a 150 ms pause between them. If your console still drops characters, slow it down with `-d 400`. Use `-v` to see what t-cmd sees while it waits for prompts.

## The command file

One command per line. Blank lines and lines starting with # are skipped. Windows line endings are cleaned up for you.

```
# set up the router
configure
set system host-name CORE-R1
commit
save
exit
```

## What counts as a failure

On the local side, any command that exits with a non zero code. On a router, any output that contains things like Invalid command, Commit failed, Nothing to delete, Syntax error or already exists. The line is flagged, the batch carries on, and the summary lists every flagged line at the end.

## Exit codes

| Code | Meaning |
|------|---------|
| 0 | everything worked |
| 1 | the batch ran but at least one line failed |
| 2 | bad command line |
| 3 | could not read the file |
| 4 | could not reach the local worker |
| 5 | could not connect to the network device |
| 6 | login failed |
| 7 | protocol not built yet or unknown |

The same list lives in `contracts/exit_codes.md`.

## What is working and what is not

Working: local terminal to terminal, Telnet with login, pacing and error flagging.

Not yet: http and https. They are registered and give exit code 7 on purpose, so adding them later does not touch the rest of the code. See `docs/ROADMAP.md`.

One thing to know about local mode: every line runs in its own shell, so a `cd` or an `export` on one line does not carry to the next line. The worker starts in the folder you ran `t-cmd --listen` from.

## Where things are

```
contracts/   the rules the code must follow (exit codes, wire format, transport interface)
docs/        architecture, usage notes, roadmap
include/     headers
src/         the program, transports are in src/transports
tests/       sample files and the test runner
tools/       helpers, including a fake VyOS console for testing
```

## Contributing

Read `CONTRIBUTOR_GUIDE.md` first. It is short. Bug reports and pull requests are welcome.

## Licence

MIT, see `LICENSE`.
