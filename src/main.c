#include "cli.h"
#include "ipc_unix.h"
#include "queue.h"
#include "tcmd.h"
#include "worker.h"

#include <signal.h>
#include <stdio.h>

int main(int argc, char **argv) {
    tcmd_config_t cfg;

    /* a dispatcher or listener that loses its peer should get an error, not die */
    signal(SIGPIPE, SIG_IGN);

    if (cli_parse(argc, argv, &cfg) != 0) return TCMD_ERR_ARGS;

    if (cfg.mode == MODE_LISTEN) return ipc_unix_listen_loop();

    cmd_queue_t q;
    queue_init(&q);
    if (queue_load_file(&q, cfg.file_path) != 0) {
        queue_free(&q);
        return TCMD_ERR_IO;
    }

    if (q.count == 0) {
        printf("[t-cmd] Notice: '%s' has no commands to run.\n", cfg.file_path);
        queue_free(&q);
        return TCMD_OK;
    }

    int rc = TCMD_OK;
    if (cfg.mode == MODE_LOCAL_DISPATCH) {
        rc = ipc_unix_dispatch_queue(&q);
    } else if (cfg.mode == MODE_NET_DISPATCH) {
        rc = worker_execute_network(&q, &cfg);
    }

    queue_free(&q);
    return rc;
}
