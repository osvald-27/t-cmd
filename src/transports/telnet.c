#include "tcmd.h"
#include "transport.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* RFC 854 Telnet commands */
#define TEL_IAC   255
#define TEL_DONT  254
#define TEL_DO    253
#define TEL_WONT  252
#define TEL_WILL  251
#define TEL_SB    250
#define TEL_SE    240

#define TEL_QUIET_MS 400   /* how long we wait for more output when no prompt is seen */

static void sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts = {
        .tv_sec = ms / 1000,
        .tv_nsec = (long)(ms % 1000) * 1000000L
    };
    nanosleep(&ts, NULL);
}

static int send_raw(int fd, const void *buf, size_t len) {
    const unsigned char *p = (const unsigned char *)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

/* A control sequence can arrive cut in two by TCP. The unfinished part is kept here
   and put in front of the next read, even when that read happens in a later call. */
#define TEL_CARRY_MAX 3   /* longest carry: IAC SB and a lone IAC that may start IAC SE */

typedef struct {
    unsigned char carry[TEL_CARRY_MAX];
    size_t carry_len;
} telnet_state_t;

/* Removes Telnet control bytes from what we received and refuses every option the
   other side offers (WILL becomes DONT, DO becomes WONT). Returns the clean length.
   A sequence the input ends in the middle of is not judged: its bytes go to carry
   (at most TEL_CARRY_MAX) and *carry_len says how many, so the caller can put them
   in front of the next read. A cut subnegotiation keeps only IAC SB, plus a final
   IAC if one is waiting for its SE, because what is inside is thrown away anyway. */
static size_t filter_iac_bytes(int fd, const unsigned char *in, size_t in_len, char *out,
                               unsigned char *carry, size_t *carry_len) {
    size_t out_idx = 0;
    size_t i = 0;
    *carry_len = 0;

    while (i < in_len) {
        if (in[i] == TEL_IAC) {
            if (i + 1 >= in_len) {
                carry[(*carry_len)++] = TEL_IAC;
                break;
            }
            unsigned char cmd = in[i + 1];

            if (cmd == TEL_IAC) {
                out[out_idx++] = (char)TEL_IAC;
                i += 2;
            } else if (cmd == TEL_WILL || cmd == TEL_WONT || cmd == TEL_DO || cmd == TEL_DONT) {
                if (i + 2 >= in_len) {
                    carry[(*carry_len)++] = TEL_IAC;
                    carry[(*carry_len)++] = cmd;
                    break;
                }
                unsigned char reply[3] = {
                    TEL_IAC,
                    (cmd == TEL_WILL || cmd == TEL_WONT) ? TEL_DONT : TEL_WONT,
                    in[i + 2]
                };
                (void)send_raw(fd, reply, sizeof(reply));
                i += 3;
            } else if (cmd == TEL_SB) {
                /* skip to IAC SE; inside, IAC IAC is a data byte and not the end */
                i += 2;
                bool done = false;
                while (i < in_len) {
                    if (in[i] != TEL_IAC) { i++; continue; }
                    if (i + 1 >= in_len) break;
                    i += 2;
                    if (in[i - 1] == TEL_SE) { done = true; break; }
                }
                if (!done) {
                    carry[(*carry_len)++] = TEL_IAC;
                    carry[(*carry_len)++] = TEL_SB;
                    if (i < in_len) carry[(*carry_len)++] = TEL_IAC;
                    break;
                }
            } else {
                i += 2;
            }
        } else {
            if (in[i] != '\0') out[out_idx++] = (char)in[i];
            i++;
        }
    }
    out[out_idx] = '\0';
    return out_idx;
}

/* Looks at the tail of the text: shell or router prompt, login: or Password: */
static bool ends_with_prompt(const char *buf, size_t len) {
    while (len > 0 && (buf[len - 1] == ' ' || buf[len - 1] == '\r' || buf[len - 1] == '\n')) len--;
    if (len == 0) return false;

    char last = buf[len - 1];
    if (last == '$' || last == '#' || last == '>') return true;
    if (len >= 6 && strncmp(buf + len - 6, "login:", 6) == 0) return true;
    if (len >= 9 && strncmp(buf + len - 9, "Password:", 9) == 0) return true;
    return false;
}

/* Collects output until the device goes quiet. After a prompt shows up we only wait
   post_prompt_ms more, otherwise TEL_QUIET_MS. Caller frees the result. */
static char *read_until_idle_or_prompt(transport_ctx_t *ctx, int initial_timeout_ms,
                                       int post_prompt_ms) {
    int fd = ctx->sock_fd;
    telnet_state_t *st = (telnet_state_t *)ctx->proto_data;
    size_t cap = 4096;
    size_t len = 0;
    char *acc = malloc(cap);
    if (!acc) return NULL;
    acc[0] = '\0';

    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    int timeout = initial_timeout_ms;

    while (1) {
        int pr = poll(&pfd, 1, timeout);
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) break;

        /* the unfinished sequence from the last read goes first */
        unsigned char raw[TEL_CARRY_MAX + 1024];
        size_t held = st->carry_len;
        memcpy(raw, st->carry, held);
        ssize_t n = recv(fd, raw + held, sizeof(raw) - held, 0);
        if (n <= 0) break;

        char clean[sizeof(raw) + 1];
        size_t clen = filter_iac_bytes(fd, raw, held + (size_t)n, clean,
                                       st->carry, &st->carry_len);

        if (len + clen + 1 > cap) {
            cap = (len + clen + 1) * 2;
            char *nb = realloc(acc, cap);
            if (!nb) break;
            acc = nb;
        }
        memcpy(acc + len, clean, clen);
        len += clen;
        acc[len] = '\0';

        timeout = ends_with_prompt(acc, len) ? post_prompt_ms : TEL_QUIET_MS;
    }
    return acc;
}

static bool detect_cli_error(const char *output) {
    static const char *const error_patterns[] = {
        "Invalid command",
        "Commit failed",
        "Nothing to delete",
        "Syntax error",
        "already exists",
        "does not exist",
        "No such file or directory",
        "Set failed",
        "Delete failed",
        NULL
    };
    if (!output) return false;
    for (size_t i = 0; error_patterns[i] != NULL; i++) {
        if (strstr(output, error_patterns[i]) != NULL) return true;
    }
    return false;
}

static int telnet_connect(transport_ctx_t *ctx, const char *host, int port) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);

    int gai = getaddrinfo(host, port_str, &hints, &res);
    if (gai != 0) {
        fprintf(stderr, "[t-cmd] Address error for %s: %s\n", host, gai_strerror(gai));
        return TCMD_ERR_NET;
    }

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        perror("[t-cmd] socket");
        freeaddrinfo(res);
        return TCMD_ERR_NET;
    }

    int flag = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));

    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        fprintf(stderr, "[t-cmd] Failed to connect to %s:%d (%s)\n", host, port, strerror(errno));
        close(fd);
        freeaddrinfo(res);
        return TCMD_ERR_NET;
    }

    freeaddrinfo(res);

    telnet_state_t *st = calloc(1, sizeof(*st));
    if (!st) {
        fprintf(stderr, "[t-cmd] Out of memory\n");
        close(fd);
        return TCMD_ERR_NET;
    }
    ctx->proto_data = st;
    ctx->sock_fd = fd;
    return TCMD_OK;
}

static int telnet_authenticate(transport_ctx_t *ctx, const char *user, const char *pass) {
    /* a bare newline wakes up QEMU and GNS3 serial consoles */
    (void)send_raw(ctx->sock_fd, "\r\n", 2);

    char *banner = read_until_idle_or_prompt(ctx, 1500, 250);
    if (!banner) return TCMD_ERR_NET;

    if (ctx->verbose) printf("[telnet-debug] Initial banner:\n%s\n", banner);

    if (strstr(banner, "login:") == NULL) {
        if (banner[0] == '\0') {
            printf("[t-cmd] Connected. The console sent nothing yet, continuing anyway.\n");
        } else {
            printf("[t-cmd] Connected. Console is already at a prompt.\n");
        }
        free(banner);
        return TCMD_OK;
    }
    free(banner);

    char line[300];
    snprintf(line, sizeof(line), "%s\r", user);
    (void)send_raw(ctx->sock_fd, line, strlen(line));

    char *pass_prompt = read_until_idle_or_prompt(ctx, 2000, 250);
    bool got_pass_prompt = pass_prompt && strstr(pass_prompt, "Password:") != NULL;
    free(pass_prompt);
    if (!got_pass_prompt) {
        fprintf(stderr, "[t-cmd] Authentication failed: no password prompt after username '%s'\n", user);
        return TCMD_ERR_AUTH;
    }

    snprintf(line, sizeof(line), "%s\r", pass);
    (void)send_raw(ctx->sock_fd, line, strlen(line));

    char *post_login = read_until_idle_or_prompt(ctx, 2500, 300);
    bool bad = !post_login ||
               strstr(post_login, "Login incorrect") != NULL ||
               strstr(post_login, "login:") != NULL;
    if (ctx->verbose && post_login) printf("[telnet-debug] After login:\n%s\n", post_login);
    free(post_login);

    if (bad) {
        fprintf(stderr, "[t-cmd] Authentication failed for user '%s'\n", user);
        return TCMD_ERR_AUTH;
    }

    printf("[t-cmd] Connected and logged in as '%s'.\n", user);
    return TCMD_OK;
}

static int telnet_execute_line(transport_ctx_t *ctx, const char *cmd,
                               char **out_buf, bool *had_error) {
    *had_error = false;
    *out_buf = NULL;

    size_t cmd_len = strlen(cmd);
    char *payload = malloc(cmd_len + 2);
    if (!payload) return TCMD_ERR_NET;
    memcpy(payload, cmd, cmd_len);
    payload[cmd_len] = '\r';
    payload[cmd_len + 1] = '\0';

    int sent = send_raw(ctx->sock_fd, payload, cmd_len + 1);
    free(payload);
    if (sent != 0) return TCMD_ERR_NET;

    /* commit and save can take a while on a router, give them longer */
    int wait_ms = (strncmp(cmd, "commit", 6) == 0 || strncmp(cmd, "save", 4) == 0) ? 5000 : 1500;
    char *resp = read_until_idle_or_prompt(ctx, wait_ms, 250);
    if (!resp) return TCMD_ERR_NET;

    *out_buf = resp;
    if (detect_cli_error(resp)) *had_error = true;

    /* the pacing pause, so a slow serial console is not flooded */
    sleep_ms(ctx->delay_ms);
    return TCMD_OK;
}

static void telnet_disconnect(transport_ctx_t *ctx) {
    if (ctx && ctx->sock_fd >= 0) {
        close(ctx->sock_fd);
        ctx->sock_fd = -1;
    }
    if (ctx) {
        free(ctx->proto_data);
        ctx->proto_data = NULL;
    }
}

const transport_ops_t telnet_transport_ops = {
    .name         = "telnet",
    .connect      = telnet_connect,
    .authenticate = telnet_authenticate,
    .execute_line = telnet_execute_line,
    .disconnect   = telnet_disconnect
};
