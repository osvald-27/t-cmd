#ifndef CLI_H
#define CLI_H

#include <stdbool.h>

typedef enum {
    MODE_NONE = 0,
    MODE_LISTEN,
    MODE_LOCAL_DISPATCH,
    MODE_NET_DISPATCH
} tcmd_mode_t;

typedef struct {
    tcmd_mode_t mode;
    const char *file_path;
    char host[256];
    int  port;
    char proto[32];
    char user[128];
    char pass[128];
    int  delay_ms;
    bool verbose;
} tcmd_config_t;

/* Returns 0 on success, -1 on a bad command line (message already printed). */
int  cli_parse(int argc, char **argv, tcmd_config_t *cfg);
void cli_print_usage(const char *prog_name);

#endif /* CLI_H */
