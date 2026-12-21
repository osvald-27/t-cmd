#include "cli.h"
#include "tcmd.h"

#include <ctype.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cli_print_usage(const char *prog_name) {
    fprintf(stderr,
        "t-cmd v%s - Multi-Transport Cross-Terminal Command Runner\n\n"
        "Usage:\n"
        "  %s --listen | -l\n"
        "      Start the local worker in this terminal.\n\n"
        "  %s <commands.txt>\n"
        "      Send the commands to the worker running in another terminal.\n\n"
        "  %s <commands.txt> -n <port|host:port> [--ip <host>] [-p <proto>] [options]\n"
        "      Run the commands against a network device (for example VyOS over Telnet).\n\n"
        "Options:\n"
        "  -l, --listen          Run as the local terminal worker\n"
        "  -n, --net <target>    Port (5006) or host:port (192.168.1.10:23)\n"
        "  -i, --ip <address>    Target IP or hostname (default: %s)\n"
        "                        -ip with a single dash works too\n"
        "  -p, --prot <proto>    Protocol: telnet (default), http, https\n"
        "  -u, --user <user>     Login username (default: %s)\n"
        "  -w, --pass <pass>     Login password (default: %s)\n"
        "  -d, --delay <ms>      Pause between commands in ms (default: %d)\n"
        "  -v, --verbose         Show protocol and prompt debug output\n"
        "  -V, --version         Print the version and exit\n"
        "  -h, --help            Show this help\n",
        TCMD_VERSION, prog_name, prog_name, prog_name,
        TCMD_DEFAULT_HOST, TCMD_DEFAULT_USER, TCMD_DEFAULT_PASS, TCMD_DEFAULT_DELAY_MS);
}

/* Accepts "5006" or "host:port". If the host was already given with --ip, it is kept. */
static int parse_net_target(const char *target, char *host_out, size_t host_len,
                            int *port_out, bool host_already_set) {
    if (!target || !*target) return -1;

    const char *colon = strchr(target, ':');
    char *endptr = NULL;
    long p = 0;

    if (!colon) {
        p = strtol(target, &endptr, 10);
        if (*endptr != '\0' || p <= 0 || p > 65535) return -1;
        if (!host_already_set) {
            snprintf(host_out, host_len, "%s", TCMD_DEFAULT_HOST);
        }
        *port_out = (int)p;
        return 0;
    }

    size_t hlen = (size_t)(colon - target);
    if (hlen == 0 || hlen >= host_len) return -1;

    p = strtol(colon + 1, &endptr, 10);
    if (*(colon + 1) == '\0' || *endptr != '\0' || p <= 0 || p > 65535) return -1;

    if (!host_already_set) {
        memcpy(host_out, target, hlen);
        host_out[hlen] = '\0';
    }
    *port_out = (int)p;
    return 0;
}

/* getopt_long reads "-ip" as -i with the value "p", so t-cmd would quietly try a host
 * called "p". Turn an exact "-ip" into "--ip" before parsing. When "-ip" is the value of
 * a flag that takes one (as in "-u -ip"), it is left alone. */
static void rewrite_single_dash_ip(int argc, char **argv, const char *short_opts,
                                   const struct option *long_opts) {
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];

        if (strcmp(arg, "--") == 0) return;   /* nothing after this is an option */
        if (strcmp(arg, "-ip") == 0) {
            argv[i] = "--ip";
            continue;
        }
        if (arg[0] != '-' || arg[1] == '\0') continue;

        if (arg[1] == '-') {
            /* "--user value" uses the next argument, "--user=value" does not */
            const char *name = arg + 2;
            if (strchr(name, '=')) continue;
            size_t len = strlen(name);
            for (const struct option *o = long_opts; o->name; ++o) {
                if (o->has_arg == required_argument && strncmp(o->name, name, len) == 0) {
                    ++i;
                    break;
                }
            }
            continue;
        }

        /* Short flags, possibly grouped like "-vu". A flag that takes a value uses the
         * rest of the argument, or the next argument when it is the last letter. */
        for (const char *c = arg + 1; *c; ++c) {
            const char *spec = (*c == ':') ? NULL : strchr(short_opts, *c);
            if (!spec) break;
            if (spec[1] == ':') {
                if (c[1] == '\0') ++i;
                break;
            }
        }
    }
}

int cli_parse(int argc, char **argv, tcmd_config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->host,  sizeof(cfg->host),  "%s", TCMD_DEFAULT_HOST);
    snprintf(cfg->proto, sizeof(cfg->proto), "%s", TCMD_DEFAULT_PROTO);
    snprintf(cfg->user,  sizeof(cfg->user),  "%s", TCMD_DEFAULT_USER);
    snprintf(cfg->pass,  sizeof(cfg->pass),  "%s", TCMD_DEFAULT_PASS);
    cfg->delay_ms = TCMD_DEFAULT_DELAY_MS;

    static const struct option long_opts[] = {
        {"listen",  no_argument,       NULL, 'l'},
        {"net",     required_argument, NULL, 'n'},
        {"ip",      required_argument, NULL, 'i'},
        {"prot",    required_argument, NULL, 'p'},
        {"user",    required_argument, NULL, 'u'},
        {"pass",    required_argument, NULL, 'w'},
        {"delay",   required_argument, NULL, 'd'},
        {"verbose", no_argument,       NULL, 'v'},
        {"version", no_argument,       NULL, 'V'},
        {"help",    no_argument,       NULL, 'h'},
        {NULL, 0, NULL, 0}
    };

    bool has_listen = false;
    bool has_net = false;
    bool has_ip = false;
    int opt;
    static const char short_opts[] = "ln:i:p:u:w:d:vVh";

    rewrite_single_dash_ip(argc, argv, short_opts, long_opts);

    optind = 1;
    while ((opt = getopt_long(argc, argv, short_opts, long_opts, NULL)) != -1) {
        switch (opt) {
            case 'l':
                has_listen = true;
                break;
            case 'n':
                has_net = true;
                if (parse_net_target(optarg, cfg->host, sizeof(cfg->host), &cfg->port, has_ip) != 0) {
                    fprintf(stderr, "[t-cmd] Error: Invalid network target '%s'\n", optarg);
                    return -1;
                }
                break;
            case 'i':
                if (!*optarg || strlen(optarg) >= sizeof(cfg->host)) {
                    fprintf(stderr, "[t-cmd] Error: Invalid IP or host '%s'\n", optarg);
                    return -1;
                }
                snprintf(cfg->host, sizeof(cfg->host), "%s", optarg);
                has_ip = true;
                break;
            case 'p':
                snprintf(cfg->proto, sizeof(cfg->proto), "%s", optarg);
                for (char *c = cfg->proto; *c; ++c) *c = (char)tolower((unsigned char)*c);
                break;
            case 'u':
                snprintf(cfg->user, sizeof(cfg->user), "%s", optarg);
                break;
            case 'w':
                snprintf(cfg->pass, sizeof(cfg->pass), "%s", optarg);
                break;
            case 'd': {
                char *endptr = NULL;
                long d = strtol(optarg, &endptr, 10);
                if (*optarg == '\0' || *endptr != '\0' || d < 0 || d > 60000) {
                    fprintf(stderr, "[t-cmd] Error: Invalid delay '%s'\n", optarg);
                    return -1;
                }
                cfg->delay_ms = (int)d;
                break;
            }
            case 'v':
                cfg->verbose = true;
                break;
            case 'V':
                printf("t-cmd %s\n", TCMD_VERSION);
                exit(TCMD_OK);
            case 'h':
                cli_print_usage(argv[0]);
                exit(TCMD_OK);
            default:
                cli_print_usage(argv[0]);
                return -1;
        }
    }

    /* "t-cmd listen" works the same as "t-cmd --listen" */
    if (!has_listen && optind < argc && strcmp(argv[optind], "listen") == 0) {
        has_listen = true;
        optind++;
    }

    if (has_listen) {
        if (has_net || has_ip || optind < argc) {
            fprintf(stderr, "[t-cmd] Error: --listen cannot be combined with a file, --net or --ip.\n");
            return -1;
        }
        cfg->mode = MODE_LISTEN;
        return 0;
    }

    /* --ip alone: pick the usual port for the protocol */
    if (has_ip && !has_net) {
        cfg->port = (strcmp(cfg->proto, "http") == 0)  ? 80 :
                    (strcmp(cfg->proto, "https") == 0) ? 443 : 23;
        has_net = true;
    }

    if (optind >= argc) {
        fprintf(stderr, "[t-cmd] Error: Missing command file path.\n\n");
        cli_print_usage(argv[0]);
        return -1;
    }

    cfg->file_path = argv[optind++];
    if (optind < argc) {
        fprintf(stderr, "[t-cmd] Error: Unexpected extra argument '%s'.\n", argv[optind]);
        return -1;
    }

    cfg->mode = has_net ? MODE_NET_DISPATCH : MODE_LOCAL_DISPATCH;
    return 0;
}
