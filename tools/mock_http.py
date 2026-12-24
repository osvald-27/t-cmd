#!/usr/bin/env python3
"""A tiny fake HTTP command endpoint for testing the http transport.

Usage: python3 tools/mock_http.py [port] [--chunked] [--token <secret>]

Accepts POST /api/v1/exec with a plain-text command body. Any command containing
"bogus" receives HTTP 400 with "Invalid command: [bogus]" so t-cmd flags the line
and continues the batch.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import sys

CHUNKED = False
EXPECTED_TOKEN = None


class MockHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        pass

    def _send_body(self, status, text):
        data = text.encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        if CHUNKED:
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            mid = len(data) // 2
            for part in (data[:mid], data[mid:]):
                if part:
                    self.wfile.write(f"{len(part):x}\r\n".encode("ascii"))
                    self.wfile.write(part + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
        else:
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        self.wfile.flush()

    def do_POST(self):
        if self.path != "/api/v1/exec":
            self._send_body(404, f"Unknown endpoint: {self.path}\n")
            return

        if EXPECTED_TOKEN is not None:
            auth = self.headers.get("Authorization", "")
            if auth != f"Bearer {EXPECTED_TOKEN}":
                self._send_body(401, "Unauthorized: invalid API token\n")
                return

        length = int(self.headers.get("Content-Length", "0"))
        cmd = self.rfile.read(length).decode("utf-8", errors="replace")

        if "bogus" in cmd:
            self._send_body(400, f"Invalid command: [{cmd}]\n")
        else:
            self._send_body(200, f"{cmd}\n")


def main():
    global CHUNKED, EXPECTED_TOKEN
    port = 15080
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        if args[i] == "--chunked":
            CHUNKED = True
        elif args[i] == "--token" and i + 1 < len(args):
            EXPECTED_TOKEN = args[i + 1]
            i += 1
        else:
            port = int(args[i])
        i += 1

    srv = ThreadingHTTPServer(("127.0.0.1", port), MockHandler)
    print(f"mock http listening on 127.0.0.1:{port}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
