#!/usr/bin/env python3
"""A tiny fake VyOS console for testing the telnet transport without GNS3.

Usage: python3 tools/mock_vyos.py [port]     (default port 15023)

It sends Telnet option offers, asks for login and password (vyos / vyos),
then answers every line with a prompt. Any line containing "bogus" gets an
"Invalid command" reply so t-cmd has an error to flag.
"""
import socket
import sys
import threading

IAC, DONT, DO, WONT, WILL = 255, 254, 253, 252, 251
PROMPT = b"vyos@vyos:~$ "


def read_line(conn):
    """Reads bytes until a carriage return, dropping Telnet control bytes."""
    buf = b""
    while True:
        data = conn.recv(1)
        if not data:
            return None
        b = data[0]
        if b == IAC:
            conn.recv(2)  # the command and option bytes
            continue
        if b in (13, 10):
            if b == 13:
                return buf.decode(errors="ignore")
            continue
        buf += data


def handle(conn):
    try:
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
        conn.sendall(b"\r\nWelcome to VyOS\r\n" + PROMPT)
        while True:
            cmd = read_line(conn)
            if cmd is None:
                return
            reply = cmd.encode() + b"\r\n"
            if "bogus" in cmd:
                reply += b"Invalid command: [bogus]\r\n"
            conn.sendall(reply + PROMPT)
    except OSError:
        pass
    finally:
        conn.close()


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 15023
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
