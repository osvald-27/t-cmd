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

## Stubs

A protocol that is not built yet still registers itself, and its connect returns TCMD_ERR_PROTO_UNSUPPORTED with a clear message. That is how http and https work today.
