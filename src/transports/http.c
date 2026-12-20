#include "tcmd.h"
#include "transport.h"

#include <stdio.h>

/* Placeholder so the protocol is registered and the CLI accepts "-p http".
   Real work goes here in v1.1, nothing outside this file should need to change. */

static int http_connect(transport_ctx_t *ctx, const char *host, int port) {
    (void)ctx;
    fprintf(stderr, "[t-cmd] HTTP transport is not built yet for http://%s:%d\n"
                    "        Status: HTTP/1.1 command backend, planned for v1.1.\n", host, port);
    return TCMD_ERR_PROTO_UNSUPPORTED;
}

static int http_authenticate(transport_ctx_t *ctx, const char *user, const char *pass) {
    (void)ctx; (void)user; (void)pass;
    return TCMD_ERR_PROTO_UNSUPPORTED;
}

static int http_execute_line(transport_ctx_t *ctx, const char *cmd,
                             char **out_buf, bool *had_error) {
    (void)ctx; (void)cmd;
    if (out_buf) *out_buf = NULL;
    if (had_error) *had_error = true;
    return TCMD_ERR_PROTO_UNSUPPORTED;
}

static void http_disconnect(transport_ctx_t *ctx) {
    (void)ctx;
}

const transport_ops_t http_transport_ops = {
    .name         = "http",
    .connect      = http_connect,
    .authenticate = http_authenticate,
    .execute_line = http_execute_line,
    .disconnect   = http_disconnect
};
