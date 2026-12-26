# Transport contract

Every protocol (telnet, http, https, whatever comes next) fills in one `transport_ops_t` from `include/transport.h`. The core code only talks to a protocol through these four functions.

## connect(ctx, host, port)

Open the connection and keep what you need in `ctx`. Return TCMD_OK, or TCMD_ERR_NET if it could not connect. Print your own error message to stderr.

## authenticate(ctx, user, pass)

Log in if the device asks for it. If it is already logged in, do nothing and return TCMD_OK. Return TCMD_ERR_AUTH on a bad login.

## execute_line(ctx, cmd, out_buf, had_error)

Send one command and collect the answer.

1. Set `*out_buf` to a malloc'd string with the device output, or NULL. The caller frees it.
2. Set `*had_error` to true if the output shows the command failed. Still return TCMD_OK in that case, because the line ran and the batch must carry on.
3. Return a TCMD_ERR code only when the transport itself broke (connection dropped, send failed).
4. Do the pacing pause (`ctx->delay_ms`) inside this function.

## disconnect(ctx)

Close everything. It must be safe to call after a failed connect.

## HTTP/1.1 wire format

The `http` transport sends each command as an HTTP/1.1 request over a persistent TCP connection (reconnecting if the server closes the connection between lines):

- **Request:** `POST /api/v1/exec HTTP/1.1`
- **Headers:**
  - `Host: <host>:<port>`
  - `Content-Type: text/plain; charset=utf-8`
  - `Content-Length: <byte length of cmd>`
  - `Authorization: Bearer <pass>` (sent when `-w` / `pass` is non-empty)
  - `Connection: keep-alive`
- **Body:** The raw command string (`cmd`, without a trailing newline), so quotes and special characters arrive verbatim.
- **Response:**
  - Parses the HTTP status line, headers (`Content-Length` or `Transfer-Encoding: chunked`, and `Connection: close`), and response body.
  - Status `200`–`299`: `*had_error = false`, `*out_buf` holds the response body, returns `TCMD_OK`.
  - Status `400`–`599`: `*had_error = true`, `*out_buf` holds the response body, returns `TCMD_OK`.
  - Connection failure, timeout, or malformed HTTP response: returns `TCMD_ERR_NET`.

## Stubs

A protocol that is not built yet still registers itself, and its connect returns TCMD_ERR_PROTO_UNSUPPORTED with a clear message. That is how http and https work today.
