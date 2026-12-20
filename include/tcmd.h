#ifndef TCMD_H
#define TCMD_H

#include <stdbool.h>
#include <stddef.h>

#define TCMD_VERSION "1.0.0"

/* Exit codes. Same list lives in contracts/exit_codes.md, keep them in sync. */
#define TCMD_OK                     0
#define TCMD_ERR_BATCH_FAILED       1
#define TCMD_ERR_ARGS               2
#define TCMD_ERR_IO                 3
#define TCMD_ERR_IPC                4
#define TCMD_ERR_NET                5
#define TCMD_ERR_AUTH               6
#define TCMD_ERR_PROTO_UNSUPPORTED  7

/* Defaults */
#define TCMD_DEFAULT_HOST           "127.0.0.1"
#define TCMD_DEFAULT_PROTO          "telnet"
#define TCMD_DEFAULT_USER           "vyos"
#define TCMD_DEFAULT_PASS           "vyos"
#define TCMD_DEFAULT_DELAY_MS       150

/* Wire format between the dispatcher and the listener, see contracts/ipc_wire_format.md */
#define TCMD_IPC_END_MARKER         "END_BATCH"
#define TCMD_IPC_EXIT_PREFIX        "\x1e" "TCMD_EXIT:"

#endif /* TCMD_H */
