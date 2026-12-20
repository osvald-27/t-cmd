#ifndef WORKER_H
#define WORKER_H

#include "cli.h"
#include "queue.h"

/* Called with every piece of text the worker prints, so it can be copied to a socket. */
typedef void (*worker_stream_cb_t)(const char *text, void *user_data);

int worker_execute_local(cmd_queue_t *q, const char *shell_path,
                         worker_stream_cb_t stream_cb, void *cb_data);

int worker_execute_network(cmd_queue_t *q, const tcmd_config_t *cfg);

#endif /* WORKER_H */
