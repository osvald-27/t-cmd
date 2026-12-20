# Local IPC wire format

Used between `t-cmd <file>` (the dispatcher) and `t-cmd --listen` (the worker).

Socket: AF_UNIX stream at `/tmp/t-cmd-<euid>.sock`, permissions 0600. One socket per user.

## Dispatcher to worker

Text, one line at a time, each ending in a newline.

```
<line_number><TAB><command>
<line_number><TAB><command>
END_BATCH
```

1. The line number is the line in the original file, so reports point to the right place.
2. Only the first TAB separates the number from the command. The command may contain TABs.
3. END_BATCH means the batch is complete and the worker can start running it.
4. A visit with no commands (a plain connect and close) is ignored. The worker uses this to check whether another worker is alive.

## Worker to dispatcher

Live output as text, exactly what the worker prints on its own terminal. The last line is:

```
<0x1E>TCMD_EXIT:<code>
```

1. 0x1E is the ASCII record separator. It is there so a command that prints "TCMD_EXIT:" cannot fake the end.
2. The code is one of the codes in `exit_codes.md`, normally 0 or 1.
3. If the dispatcher never sees this line before the socket closes, it exits with code 4.

## Rules

1. One batch per connection.
2. The worker runs batches one at a time.
3. The worker deletes the socket file when it stops on SIGINT or SIGTERM.
