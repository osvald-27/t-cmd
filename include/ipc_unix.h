#ifndef IPC_UNIX_H
#define IPC_UNIX_H

#include <stddef.h>
#include "queue.h"

int ipc_unix_socket_path(char *buf, size_t len);
int ipc_unix_listen_loop(void);
int ipc_unix_dispatch_queue(const cmd_queue_t *q);

#endif /* IPC_UNIX_H */
