#!/usr/bin/env python3
"""A tiny fake VyOS console for testing the telnet transport without GNS3.

Usage: python3 tools/mock_vyos.py [port] [--split]     (default port 15023)

It sends Telnet option offers, asks for login and password (vyos / vyos),
then answers every line with a prompt. Any line containing "bogus" gets an
"Invalid command" reply so t-cmd has an error to flag.

With --split it cuts its Telnet control sequences in two with a short pause
between the pieces, so t-cmd sees them in separate reads, and prints every
refusal it gets back (for example "refused: DONT 1") on stdout.
"""
import socket
import sys
import threading
import time

IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240
NAMES = {DONT: "DONT", DO: "DO", WONT: "WONT", WILL: "WILL"}
PROMPT = b"vyos@vyos:~$ "
SPLIT = False


def send_pieces(conn, *pieces):
    """Sends each piece on its own, with a pause so they arrive as separate reads."""
    for i, piece in enumerate(pieces):
        if i:
            time.sleep(0.15)
        conn.sendall(piece)


def read_line(conn):
    """Reads bytes until a carriage return, dropping Telnet control bytes."""
    buf = b""
    while True:
        data = conn.recv(1)
        if not data:
            return None
        b = data[0]
        if b == IAC:
            rest = conn.recv(2, socket.MSG_WAITALL)  # the command and option bytes
            if SPLIT and len(rest) == 2:
                print("refused: %s %d" % (NAMES.get(rest[0], rest[0]), rest[1]), flush=True)
            continue
        if b in (13, 10):
            if b == 13:
                return buf.decode(errors="ignore")
            continue
        buf += data


def handle(conn):
    try:
        if SPLIT:
            # each offer is cut after its IAC or after its command byte
            send_pieces(conn, bytes([IAC]), bytes([WILL, 1, IAC, DO]), bytes([24]))
        else:
            conn.sendall(bytes([IAC, WILL, 1, IAC, DO, 24]))
        # wait for the wake up newline
        if read_line(conn) is None:
            return
        conn.sendall(b"\r\nvyos login: ")
        user = read_line(conn)
        conn.sendall(b"Password: ")
        pw = read_line(conn)
        if user != "vyos" or pw != "vyos":
            conn.sendall(b"\r\nLogin incorrect\r\nvyos login: ")
            return
        # in split mode a lone IAC follows the prompt and the first answer completes it
        conn.sendall(b"\r\nWelcome to VyOS\r\n" + PROMPT + (bytes([IAC]) if SPLIT else b""))
        while True:
            cmd = read_line(conn)
            if cmd is None:
                return
            reply = cmd.encode() + b"\r\n"
            if "bogus" in cmd:
                reply += b"Invalid command: [bogus]\r\n"
            if not SPLIT:
                conn.sendall(reply + PROMPT)
                continue
            # the IAC left at the end of the last answer finishes here, in the next one
            send_pieces(
                conn,
                bytes([DO, 31]) + reply + b"byte [" + bytes([IAC]),
                bytes([IAC]) + b"] sub [" + bytes([IAC, SB, 24]),
                b"\x00leak" + bytes([IAC, IAC]) + b"leak" + bytes([IAC]),
                bytes([SE]) + b"] end\r\n" + PROMPT + bytes([IAC]),
            )
    except OSError:
        pass
    finally:
        conn.close()


def main():
    global SPLIT
    args = [a for a in sys.argv[1:] if a != "--split"]
    SPLIT = len(args) != len(sys.argv) - 1
    port = int(args[0]) if args else 15023
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(4)
    print("mock vyos listening on 127.0.0.1:%d" % port, flush=True)
    while True:
        conn, _ = srv.accept()
        threading.Thread(target=handle, args=(conn,), daemon=True).start()


if __name__ == "__main__":
    main()
