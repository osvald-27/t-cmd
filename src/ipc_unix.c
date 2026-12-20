#include "ipc_unix.h"
#include "tcmd.h"
#include "worker.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static volatile sig_atomic_t g_keep_running = 1;

static void handle_stop_signal(int sig) {
    (void)sig;
    g_keep_running = 0;
}

int ipc_unix_socket_path(char *buf, size_t len) {
    int n = snprintf(buf, len, "/tmp/t-cmd-%u.sock", (unsigned int)geteuid());
    return (n > 0 && (size_t)n < len) ? 0 : -1;
}

static ssize_t write_all(int fd, const void *buf, size_t count) {
    const char *p = (const char *)buf;
    size_t sent = 0;
    while (sent < count) {
        ssize_t n = write(fd, p + sent, count - sent);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        sent += (size_t)n;
    }
    return (ssize_t)sent;
}

static void stream_to_client_cb(const char *text, void *user_data) {
    int client_fd = *(int *)user_data;
    if (client_fd >= 0 && text) (void)write_all(client_fd, text, strlen(text));
}

static int make_addr(struct sockaddr_un *addr, const char *path) {
    memset(addr, 0, sizeof(*addr));
    addr->sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr->sun_path)) return -1;
    strcpy(addr->sun_path, path);
    return 0;
}

/* True if something already answers on the socket, so we do not steal it. */
static bool another_listener_alive(const char *path) {
    struct sockaddr_un addr;
    if (make_addr(&addr, path) != 0) return false;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;
    bool alive = (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    close(fd);
    return alive;
}

/* Reads one batch from the dispatcher into q. Returns after END_BATCH or when the client leaves. */
static void read_batch(int client_fd, cmd_queue_t *q) {
    FILE *fp = fdopen(dup(client_fd), "r");
    if (!fp) return;

    char *line = NULL;
    size_t cap = 0;
    ssize_t nread;

    while ((nread = getline(&line, &cap, fp)) != -1) {
        while (nread > 0 && (line[nread - 1] == '\n' || line[nread - 1] == '\r')) {
            line[--nread] = '\0';
        }
        if (strcmp(line, TCMD_IPC_END_MARKER) == 0) break;

        char *tab = strchr(line, '\t');
        if (tab) {
            *tab = '\0';
            size_t lnum = (size_t)strtoull(line, NULL, 10);
            queue_push(q, lnum, tab + 1);
        }
    }
    free(line);
    fclose(fp);
}

int ipc_unix_listen_loop(void) {
    char sock_path[108];
    if (ipc_unix_socket_path(sock_path, sizeof(sock_path)) != 0) {
        fprintf(stderr, "[t-cmd] Error: Socket path too long.\n");
        return TCMD_ERR_IPC;
    }

    if (another_listener_alive(sock_path)) {
        fprintf(stderr, "[t-cmd] Error: A worker is already listening on %s.\n"
                        "        Stop it first, or use that terminal.\n", sock_path);
        return TCMD_ERR_IPC;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    unlink(sock_path);
    int listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("[t-cmd] socket");
        return TCMD_ERR_IPC;
    }

    struct sockaddr_un addr;
    make_addr(&addr, sock_path);
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        perror("[t-cmd] bind");
        close(listen_fd);
        return TCMD_ERR_IPC;
    }
    chmod(sock_path, 0600);

    if (listen(listen_fd, 8) != 0) {
        perror("[t-cmd] listen");
        close(listen_fd);
        unlink(sock_path);
        return TCMD_ERR_IPC;
    }

    const char *shell = getenv("SHELL");
    if (!shell || !*shell) shell = "/bin/sh";

    printf("[t-cmd] Worker listening on %s (shell: %s)\n", sock_path, shell);
    printf("[t-cmd] Waiting for incoming command batches (Ctrl+C to stop)...\n");
    fflush(stdout);

    while (g_keep_running) {
        /* poll with a timeout so Ctrl+C is noticed even when nobody connects */
        struct pollfd pfd = { .fd = listen_fd, .events = POLLIN };
        int pr = poll(&pfd, 1, 500);
        if (pr < 0) {
            if (errno == EINTR) continue;
            perror("[t-cmd] poll");
            break;
        }
        if (pr == 0) continue;

        int client_fd = accept(listen_fd, NULL, NULL);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            perror("[t-cmd] accept");
            continue;
        }

        cmd_queue_t q;
        queue_init(&q);
        read_batch(client_fd, &q);

        if (q.count == 0) {
            /* an empty visit, for example the "is a worker alive" check */
            close(client_fd);
            queue_free(&q);
            continue;
        }

        printf("\n[t-cmd] Received batch of %zu command(s). Executing...\n", q.count);
        fflush(stdout);

        int batch_rc = worker_execute_local(&q, shell, stream_to_client_cb, &client_fd);

        char trailer[64];
        snprintf(trailer, sizeof(trailer), "%s%d\n", TCMD_IPC_EXIT_PREFIX, batch_rc);
        (void)write_all(client_fd, trailer, strlen(trailer));

        close(client_fd);
        queue_free(&q);
        printf("[t-cmd] Waiting for incoming command batches...\n");
        fflush(stdout);
    }

    close(listen_fd);
    unlink(sock_path);
    printf("\n[t-cmd] Worker stopped and removed %s\n", sock_path);
    return TCMD_OK;
}

int ipc_unix_dispatch_queue(const cmd_queue_t *q) {
    char sock_path[108];
    if (ipc_unix_socket_path(sock_path, sizeof(sock_path)) != 0) return TCMD_ERR_IPC;

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("[t-cmd] socket");
        return TCMD_ERR_IPC;
    }

    struct sockaddr_un addr;
    make_addr(&addr, sock_path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        fprintf(stderr, "[t-cmd] Error: Cannot reach a worker at %s (%s).\n"
                        "        Start one in the other terminal with: t-cmd --listen\n",
                sock_path, strerror(errno));
        close(fd);
        return TCMD_ERR_IPC;
    }

    printf("[t-cmd] Connected to worker (%s). Dispatching %zu command(s)...\n",
           sock_path, q->count);
    fflush(stdout);

    for (size_t i = 0; i < q->count; i++) {
        char header[64];
        int hlen = snprintf(header, sizeof(header), "%zu\t", q->items[i].line_num);
        if (write_all(fd, header, (size_t)hlen) < 0 ||
            write_all(fd, q->items[i].command, strlen(q->items[i].command)) < 0 ||
            write_all(fd, "\n", 1) < 0) {
            perror("[t-cmd] write");
            close(fd);
            return TCMD_ERR_IPC;
        }
    }

    if (write_all(fd, TCMD_IPC_END_MARKER "\n", strlen(TCMD_IPC_END_MARKER) + 1) < 0) {
        perror("[t-cmd] write");
        close(fd);
        return TCMD_ERR_IPC;
    }

    FILE *fp = fdopen(fd, "r");
    if (!fp) {
        close(fd);
        return TCMD_ERR_IPC;
    }

    /* If the worker dies before sending the exit line, report that as an IPC error */
    int final_rc = TCMD_ERR_IPC;
    size_t prefix_len = strlen(TCMD_IPC_EXIT_PREFIX);
    char *line = NULL;
    size_t cap = 0;
    while (getline(&line, &cap, fp) != -1) {
        if (strncmp(line, TCMD_IPC_EXIT_PREFIX, prefix_len) == 0) {
            final_rc = atoi(line + prefix_len);
            break;
        }
        fputs(line, stdout);
        fflush(stdout);
    }
    free(line);
    fclose(fp);
    return final_rc;
}
