# Architecture

t-cmd has three jobs and a small amount of code for each job.

```
main.c          reads the command line, loads the file, picks a route
  cli.c         getopt_long parsing and the help text
  queue.c       loads the file into a list of commands
  ipc_unix.c    local mode: the listener and the dispatcher
  worker.c      runs the commands and prints the summary
  transports/   one file per protocol, picked by name at run time
```

## The three routes

1. Listen: `ipc_unix_listen_loop` waits on the socket. When a batch arrives it calls `worker_execute_local`.
2. Local dispatch: `ipc_unix_dispatch_queue` sends the queue to the listener and prints what comes back.
3. Network: `worker_execute_network` finds the protocol with `transport_get_by_name`, connects, logs in, sends each line and prints the summary.

## The queue

`queue_load_file` reads the file with getline, strips line endings, skips blank lines and comments, and stores each command with its original line number in a `cmd_item_t`. The same struct then collects the exit code, the output and the time for each command.

## The local worker

`worker_execute_local` starts one pthread that runs the commands in order. The calling thread waits on a condition variable until the thread says it is done. For each line it forks, runs `<shell> -c "<line>"` with stdout and stderr joined, reads the output and records the exit code. Everything printed goes to the listener terminal and, through a callback, to the dispatcher's socket.

## Transports

A transport is a `transport_ops_t`: connect, authenticate, execute_line, disconnect. The factory looks one up by name. Nothing else in the program knows which protocol is in use. The rules are in `contracts/transport_contract.md`.

Telnet does the following:

1. Opens a TCP socket with TCP_NODELAY.
2. Strips Telnet control bytes and answers option offers with refusals (WILL gets DONT, DO gets WONT).
3. Sends a newline to wake the console, logs in if it sees login:, and checks for a bad login.
4. For each line, sends it with a carriage return, then reads until a prompt appears and the device goes quiet. commit and save get a longer wait.
5. Looks through the answer for known error texts to flag the line.
6. Pauses for the delay so a slow serial console is not flooded.

## Known limits

1. Local mode starts a fresh shell for each line. Shell state such as cd and exported variables does not carry over.
2. The Telnet error list is tuned for VyOS. Other devices may need their own patterns.
3. A Telnet control sequence split across two network reads is not rejoined.
