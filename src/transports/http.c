#include "tcmd.h"
#include "transport.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define HTTP_CONNECT_TIMEOUT_MS 5000
#define HTTP_READ_TIMEOUT_MS    5000
#define HTTP_LONG_TIMEOUT_MS   15000
#define HTTP_MAX_HEADER_BYTES  65536

typedef struct {
    char host[256];
    int  port;
    char token[256];
    bool keep_alive;
} http_state_t;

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

static int open_tcp_socket(const char *host, int port, bool log_errors) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);

    int gai = getaddrinfo(host, port_str, &hints, &res);
    if (gai != 0) {
        if (log_errors) {
            fprintf(stderr, "[t-cmd] Address error for %s: %s\n", host, gai_strerror(gai));
        }
        return -1;
    }

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        if (log_errors) perror("[t-cmd] socket");
        freeaddrinfo(res);
        return -1;
    }

    int flag = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    if (rc != 0 && errno != EINPROGRESS) {
        if (log_errors) {
            fprintf(stderr, "[t-cmd] Failed to connect to %s:%d (%s)\n",
                    host, port, strerror(errno));
        }
        close(fd);
        freeaddrinfo(res);
        return -1;
    }

    if (rc != 0) {
        struct pollfd pfd = { .fd = fd, .events = POLLOUT };
        int pr;
        do {
            pr = poll(&pfd, 1, HTTP_CONNECT_TIMEOUT_MS);
        } while (pr < 0 && errno == EINTR);

        if (pr <= 0) {
            if (log_errors) {
                fprintf(stderr, "[t-cmd] Failed to connect to %s:%d (%s)\n",
                        host, port, pr == 0 ? "Connection timed out" : strerror(errno));
            }
            close(fd);
            freeaddrinfo(res);
            return -1;
        }

        int so_err = 0;
        socklen_t so_len = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &so_len) < 0 || so_err != 0) {
            if (log_errors) {
                fprintf(stderr, "[t-cmd] Failed to connect to %s:%d (%s)\n",
                        host, port, strerror(so_err ? so_err : errno));
            }
            close(fd);
            freeaddrinfo(res);
            return -1;
        }
    }

    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags);
    freeaddrinfo(res);
    return fd;
}

static ssize_t recv_with_timeout(int fd, void *buf, size_t len, int timeout_ms) {
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    while (1) {
        int pr = poll(&pfd, 1, timeout_ms);
        if (pr < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (pr == 0) {
            errno = ETIMEDOUT;
            return -1;
        }
        ssize_t n = recv(fd, buf, len, 0);
        if (n < 0 && errno == EINTR) continue;
        return n;
    }
}

typedef struct {
    int            fd;
    int            timeout_ms;
    unsigned char  buf[4096];
    size_t         pos;
    size_t         len;
} http_reader_t;

static void reader_init(http_reader_t *r, int fd, int timeout_ms,
                        const unsigned char *initial, size_t initial_len) {
    r->fd = fd;
    r->timeout_ms = timeout_ms;
    r->pos = 0;
    r->len = 0;
    if (initial && initial_len > 0) {
        size_t copy = initial_len < sizeof(r->buf) ? initial_len : sizeof(r->buf);
        memcpy(r->buf, initial, copy);
        r->len = copy;
    }
}

static int reader_read_exact(http_reader_t *r, unsigned char *dst, size_t n) {
    size_t got = 0;
    while (got < n) {
        if (r->pos < r->len) {
            size_t avail = r->len - r->pos;
            size_t take = avail < (n - got) ? avail : (n - got);
            memcpy(dst + got, r->buf + r->pos, take);
            r->pos += take;
            got += take;
            continue;
        }
        ssize_t nr = recv_with_timeout(r->fd, r->buf, sizeof(r->buf), r->timeout_ms);
        if (nr <= 0) return -1;
        r->pos = 0;
        r->len = (size_t)nr;
    }
    return 0;
}

static int reader_read_line(http_reader_t *r, char *line, size_t cap) {
    size_t idx = 0;
    while (1) {
        if (r->pos >= r->len) {
            ssize_t nr = recv_with_timeout(r->fd, r->buf, sizeof(r->buf), r->timeout_ms);
            if (nr <= 0) return -1;
            r->pos = 0;
            r->len = (size_t)nr;
        }
        unsigned char c = r->buf[r->pos++];
        if (c == '\n') {
            if (idx > 0 && line[idx - 1] == '\r') idx--;
            line[idx] = '\0';
            return 0;
        }
        if (idx + 1 >= cap) return -1;
        line[idx++] = (char)c;
    }
}

static int reader_read_until_eof(http_reader_t *r, char **out, size_t *out_len) {
    size_t cap = 4096;
    size_t len = 0;
    char *acc = malloc(cap);
    if (!acc) return -1;
    acc[0] = '\0';

    while (1) {
        if (r->pos < r->len) {
            size_t avail = r->len - r->pos;
            if (len + avail + 1 > cap) {
                cap = (len + avail + 1) * 2;
                char *nb = realloc(acc, cap);
                if (!nb) { free(acc); return -1; }
                acc = nb;
            }
            memcpy(acc + len, r->buf + r->pos, avail);
            len += avail;
            acc[len] = '\0';
            r->pos = r->len;
            continue;
        }
        ssize_t nr = recv_with_timeout(r->fd, r->buf, sizeof(r->buf), r->timeout_ms);
        if (nr < 0) { free(acc); return -1; }
        if (nr == 0) break;
        r->pos = 0;
        r->len = (size_t)nr;
    }

    *out = acc;
    *out_len = len;
    return 0;
}

static int reader_read_chunked(http_reader_t *r, char **out, size_t *out_len) {
    size_t cap = 4096;
    size_t len = 0;
    char *acc = malloc(cap);
    if (!acc) return -1;
    acc[0] = '\0';

    char line[256];
    while (1) {
        if (reader_read_line(r, line, sizeof(line)) != 0) {
            free(acc);
            return -1;
        }
        char *semi = strchr(line, ';');
        if (semi) *semi = '\0';

        char *endptr = NULL;
        errno = 0;
        unsigned long chunk_size = strtoul(line, &endptr, 16);
        while (*endptr == ' ' || *endptr == '\t') endptr++;
        if (errno != 0 || endptr == line || *endptr != '\0') {
            free(acc);
            return -1;
        }

        if (chunk_size == 0) {
            /* consume optional trailer headers up to blank line */
            while (1) {
                if (reader_read_line(r, line, sizeof(line)) != 0) {
                    free(acc);
                    return -1;
                }
                if (line[0] == '\0') break;
            }
            break;
        }

        if (len + chunk_size + 1 > cap) {
            cap = (len + chunk_size + 1) * 2;
            char *nb = realloc(acc, cap);
            if (!nb) { free(acc); return -1; }
            acc = nb;
        }

        if (reader_read_exact(r, (unsigned char *)acc + len, (size_t)chunk_size) != 0) {
            free(acc);
            return -1;
        }
        len += (size_t)chunk_size;
        acc[len] = '\0';

        unsigned char crlf[2];
        if (reader_read_exact(r, crlf, 2) != 0 || crlf[0] != '\r' || crlf[1] != '\n') {
            free(acc);
            return -1;
        }
    }

    *out = acc;
    *out_len = len;
    return 0;
}

static bool header_value_contains_token(const char *val, const char *token) {
    size_t tlen = strlen(token);
    const char *p = val;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ',' && *p != ' ' && *p != '\t') p++;
        size_t len = (size_t)(p - start);
        if (len == tlen && strncasecmp(start, token, tlen) == 0) return true;
    }
    return false;
}

static int parse_http_headers(char *header_block, int *status_out,
                              long long *content_length_out,
                              bool *chunked_out, bool *close_conn_out) {
    *status_out = 0;
    *content_length_out = -1;
    *chunked_out = false;
    *close_conn_out = false;

    char *line_end = strstr(header_block, "\r\n");
    if (!line_end) return -1;
    *line_end = '\0';

    if (strncmp(header_block, "HTTP/1.", 7) != 0) return -1;
    char *sp = strchr(header_block, ' ');
    if (!sp) return -1;
    while (*sp == ' ') sp++;

    char *endptr = NULL;
    long status = strtol(sp, &endptr, 10);
    if (endptr == sp || (*endptr != ' ' && *endptr != '\0') || status < 100 || status > 599) {
        return -1;
    }
    *status_out = (int)status;

    if (header_block[7] == '0') {
        *close_conn_out = true;
    }

    char *cur = line_end + 2;
    while (*cur != '\0') {
        char *next = strstr(cur, "\r\n");
        if (next) *next = '\0';
        if (*cur == '\0') break;

        char *colon = strchr(cur, ':');
        if (colon) {
            *colon = '\0';
            char *val = colon + 1;
            while (*val == ' ' || *val == '\t') val++;
            size_t vlen = strlen(val);
            while (vlen > 0 && (val[vlen - 1] == ' ' || val[vlen - 1] == '\t')) {
                val[--vlen] = '\0';
            }

            if (strcasecmp(cur, "Content-Length") == 0) {
                char *num_end = NULL;
                errno = 0;
                long long cl = strtoll(val, &num_end, 10);
                if (errno != 0 || num_end == val || *num_end != '\0' || cl < 0) return -1;
                *content_length_out = cl;
            } else if (strcasecmp(cur, "Transfer-Encoding") == 0) {
                if (header_value_contains_token(val, "chunked")) {
                    *chunked_out = true;
                }
            } else if (strcasecmp(cur, "Connection") == 0) {
                if (header_value_contains_token(val, "close")) {
                    *close_conn_out = true;
                } else if (header_value_contains_token(val, "keep-alive")) {
                    *close_conn_out = false;
                }
            }
        }

        if (!next) break;
        cur = next + 2;
    }

    return 0;
}

static bool socket_is_stale(int fd) {
    if (fd < 0) return true;
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    int pr = poll(&pfd, 1, 0);
    if (pr > 0) {
        char probe;
        ssize_t n = recv(fd, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            return true;
        }
    }
    return false;
}

static int http_connect(transport_ctx_t *ctx, const char *host, int port) {
    int fd = open_tcp_socket(host, port, true);
    if (fd < 0) return TCMD_ERR_NET;

    http_state_t *st = calloc(1, sizeof(*st));
    if (!st) {
        fprintf(stderr, "[t-cmd] Out of memory\n");
        close(fd);
        return TCMD_ERR_NET;
    }
    snprintf(st->host, sizeof(st->host), "%s", host);
    st->port = port;
    st->keep_alive = true;

    ctx->proto_data = st;
    ctx->sock_fd = fd;
    return TCMD_OK;
}

static int http_authenticate(transport_ctx_t *ctx, const char *user, const char *pass) {
    (void)user;
    http_state_t *st = (http_state_t *)ctx->proto_data;
    if (!st) return TCMD_ERR_NET;

    if (pass && pass[0] != '\0') {
        snprintf(st->token, sizeof(st->token), "%s", pass);
    } else {
        st->token[0] = '\0';
    }
    return TCMD_OK;
}

static int http_execute_line(transport_ctx_t *ctx, const char *cmd,
                             char **out_buf, bool *had_error) {
    *had_error = false;
    *out_buf = NULL;

    http_state_t *st = (http_state_t *)ctx->proto_data;
    if (!st) return TCMD_ERR_NET;

    if (!st->keep_alive || socket_is_stale(ctx->sock_fd)) {
        if (ctx->sock_fd >= 0) {
            close(ctx->sock_fd);
            ctx->sock_fd = -1;
        }
        int new_fd = open_tcp_socket(st->host, st->port, false);
        if (new_fd < 0) {
            fprintf(stderr, "[t-cmd] HTTP connection lost to %s:%d\n", st->host, st->port);
            return TCMD_ERR_NET;
        }
        ctx->sock_fd = new_fd;
        st->keep_alive = true;
    }

    size_t body_len = strlen(cmd);
    char auth_header[320];
    if (st->token[0] != '\0') {
        snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s\r\n", st->token);
    } else {
        auth_header[0] = '\0';
    }

    char header_req[1024];
    int hlen = snprintf(header_req, sizeof(header_req),
                        "POST /api/v1/exec HTTP/1.1\r\n"
                        "Host: %s:%d\r\n"
                        "Content-Type: text/plain; charset=utf-8\r\n"
                        "%s"
                        "Content-Length: %zu\r\n"
                        "Connection: keep-alive\r\n"
                        "\r\n",
                        st->host, st->port, auth_header, body_len);
    if (hlen < 0 || (size_t)hlen >= sizeof(header_req)) return TCMD_ERR_NET;

    if (ctx->verbose) {
        printf("[http-debug] POST http://%s:%d/api/v1/exec (%zu bytes)\n",
               st->host, st->port, body_len);
    }

    if (send_raw(ctx->sock_fd, header_req, (size_t)hlen) != 0 ||
        (body_len > 0 && send_raw(ctx->sock_fd, cmd, body_len) != 0)) {
        fprintf(stderr, "[t-cmd] HTTP send failed to %s:%d\n", st->host, st->port);
        close(ctx->sock_fd);
        ctx->sock_fd = -1;
        return TCMD_ERR_NET;
    }

    int timeout_ms = (strncmp(cmd, "commit", 6) == 0 || strncmp(cmd, "save", 4) == 0)
                         ? HTTP_LONG_TIMEOUT_MS
                         : HTTP_READ_TIMEOUT_MS;

    size_t raw_cap = 4096;
    size_t raw_len = 0;
    char *raw = malloc(raw_cap);
    if (!raw) return TCMD_ERR_NET;
    raw[0] = '\0';

    char *hdr_end = NULL;
    while ((hdr_end = strstr(raw, "\r\n\r\n")) == NULL) {
        if (raw_len >= HTTP_MAX_HEADER_BYTES) {
            free(raw);
            return TCMD_ERR_NET;
        }
        char chunk[1024];
        ssize_t n = recv_with_timeout(ctx->sock_fd, chunk, sizeof(chunk), timeout_ms);
        if (n <= 0) {
            fprintf(stderr, "[t-cmd] HTTP response error from %s:%d\n", st->host, st->port);
            free(raw);
            close(ctx->sock_fd);
            ctx->sock_fd = -1;
            return TCMD_ERR_NET;
        }
        if (raw_len + (size_t)n + 1 > raw_cap) {
            raw_cap = (raw_len + (size_t)n + 1) * 2;
            char *nb = realloc(raw, raw_cap);
            if (!nb) { free(raw); return TCMD_ERR_NET; }
            raw = nb;
        }
        memcpy(raw + raw_len, chunk, (size_t)n);
        raw_len += (size_t)n;
        raw[raw_len] = '\0';
    }

    size_t header_bytes = (size_t)(hdr_end - raw) + 4;
    size_t excess_len = raw_len - header_bytes;
    *hdr_end = '\0';

    int status = 0;
    long long content_length = -1;
    bool chunked = false;
    bool close_conn = false;

    if (parse_http_headers(raw, &status, &content_length, &chunked, &close_conn) != 0) {
        fprintf(stderr, "[t-cmd] Malformed HTTP response from %s:%d\n", st->host, st->port);
        free(raw);
        close(ctx->sock_fd);
        ctx->sock_fd = -1;
        return TCMD_ERR_NET;
    }

    http_reader_t reader;
    reader_init(&reader, ctx->sock_fd, timeout_ms,
                (const unsigned char *)(raw + header_bytes), excess_len);
    free(raw);

    char *resp_body = NULL;
    size_t resp_len = 0;

    if (chunked) {
        if (reader_read_chunked(&reader, &resp_body, &resp_len) != 0) {
            fprintf(stderr, "[t-cmd] Failed reading chunked HTTP body from %s:%d\n",
                    st->host, st->port);
            close(ctx->sock_fd);
            ctx->sock_fd = -1;
            return TCMD_ERR_NET;
        }
    } else if (content_length >= 0) {
        resp_len = (size_t)content_length;
        resp_body = malloc(resp_len + 1);
        if (!resp_body) return TCMD_ERR_NET;
        if (resp_len > 0 &&
            reader_read_exact(&reader, (unsigned char *)resp_body, resp_len) != 0) {
            fprintf(stderr, "[t-cmd] Truncated HTTP body from %s:%d\n", st->host, st->port);
            free(resp_body);
            close(ctx->sock_fd);
            ctx->sock_fd = -1;
            return TCMD_ERR_NET;
        }
        resp_body[resp_len] = '\0';
    } else {
        if (reader_read_until_eof(&reader, &resp_body, &resp_len) != 0) {
            free(resp_body);
            close(ctx->sock_fd);
            ctx->sock_fd = -1;
            return TCMD_ERR_NET;
        }
        close_conn = true;
    }

    if (close_conn) {
        st->keep_alive = false;
        close(ctx->sock_fd);
        ctx->sock_fd = -1;
    }

    if (ctx->verbose) {
        printf("[http-debug] HTTP %d (%zu bytes)\n", status, resp_len);
    }

    *out_buf = resp_body;
    if (status >= 400 && status <= 599) {
        *had_error = true;
    } else if (status < 200 || status >= 300) {
        *had_error = true;
    }

    sleep_ms(ctx->delay_ms);
    return TCMD_OK;
}

static void http_disconnect(transport_ctx_t *ctx) {
    if (ctx && ctx->sock_fd >= 0) {
        close(ctx->sock_fd);
        ctx->sock_fd = -1;
    }
    if (ctx) {
        free(ctx->proto_data);
        ctx->proto_data = NULL;
    }
}

const transport_ops_t http_transport_ops = {
    .name         = "http",
    .connect      = http_connect,
    .authenticate = http_authenticate,
    .execute_line = http_execute_line,
    .disconnect   = http_disconnect
};

