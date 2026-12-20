#ifndef TRANSPORT_H
#define TRANSPORT_H

#include <stdbool.h>

typedef struct transport_ctx {
    int   sock_fd;
    char  host[256];
    int   port;
    int   delay_ms;
    bool  verbose;
    void *proto_data;   /* free slot for a transport's own state */
} transport_ctx_t;

/* One of these per protocol. See contracts/transport_contract.md before changing it. */
typedef struct {
    const char *name;
    int  (*connect)(transport_ctx_t *ctx, const char *host, int port);
    int  (*authenticate)(transport_ctx_t *ctx, const char *user, const char *pass);
    int  (*execute_line)(transport_ctx_t *ctx, const char *cmd, char **out_buf, bool *had_error);
    void (*disconnect)(transport_ctx_t *ctx);
} transport_ops_t;

const transport_ops_t *transport_get_by_name(const char *name);

extern const transport_ops_t telnet_transport_ops;
extern const transport_ops_t http_transport_ops;
extern const transport_ops_t https_transport_ops;

#endif /* TRANSPORT_H */
