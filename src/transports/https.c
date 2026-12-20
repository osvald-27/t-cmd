#include "tcmd.h"
#include "transport.h"

#include <stdio.h>

/* Placeholder so the protocol is registered and the CLI accepts "-p https".
   Real work goes here in v1.1, nothing outside this file should need to change. */

static int https_connect(transport_ctx_t *ctx, const char *host, int port) {
    (void)ctx;
    fprintf(stderr, "[t-cmd] HTTPS transport is not built yet for https://%s:%d\n"
                    "        Status: TLS and the VyOS HTTPS API, planned for v1.1.\n", host, port);
    return TCMD_ERR_PROTO_UNSUPPORTED;
}

static int https_authenticate(transport_ctx_t *ctx, const char *user, const char *pass) {
    (void)ctx; (void)user; (void)pass;
    return TCMD_ERR_PROTO_UNSUPPORTED;
}

static int https_execute_line(transport_ctx_t *ctx, const char *cmd,
                             char **out_buf, bool *had_error) {
    (void)ctx; (void)cmd;
    if (out_buf) *out_buf = NULL;
    if (had_error) *had_error = true;
    return TCMD_ERR_PROTO_UNSUPPORTED;
}

static void https_disconnect(transport_ctx_t *ctx) {
    (void)ctx;
}

const transport_ops_t https_transport_ops = {
    .name         = "https",
    .connect      = https_connect,
    .authenticate = https_authenticate,
    .execute_line = https_execute_line,
    .disconnect   = https_disconnect
};
