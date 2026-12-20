#include "worker.h"
#include "tcmd.h"
#include "transport.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    cmd_queue_t       *queue;
    const char        *shell_path;
    worker_stream_cb_t stream_cb;
    void              *cb_data;
    pthread_mutex_t    lock;
    pthread_cond_t     done_cond;
    bool               finished;
} local_worker_args_t;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* Print to this terminal and copy to the stream callback (the dispatcher's socket). */
static void emit_text(local_worker_args_t *w, const char *text) {
    fputs(text, stdout);
    fflush(stdout);
    if (w->stream_cb) w->stream_cb(text, w->cb_data);
}

static void emit_fmt(local_worker_args_t *w, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

static void emit_fmt(local_worker_args_t *w, const char *fmt, ...) {
    char buf[8192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    emit_text(w, buf);
}

/* Runs one line through "<shell> -c". Output (stdout + stderr) lands in *out_buf. */
static int run_shell_command(const char *shell, const char *cmd, char **out_buf) {
    *out_buf = NULL;

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        *out_buf = strdup("pipe() failed");
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        *out_buf = strdup("fork() failed");
        return -1;
    }

    if (pid == 0) {
        /* stdin from /dev/null so a command that reads input cannot hang the batch */
        int nullfd = open("/dev/null", O_RDONLY);
        if (nullfd >= 0) {
            dup2(nullfd, STDIN_FILENO);
            close(nullfd);
        }
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        execl(shell, shell, "-c", cmd, (char *)NULL);
        _exit(127);
    }

    close(pipefd[1]);

    size_t cap = 1024;
    size_t len = 0;
    char *buf = malloc(cap);
    if (!buf) {
        close(pipefd[0]);
        waitpid(pid, NULL, 0);
        return -1;
    }
    buf[0] = '\0';

    char chunk[512];
    ssize_t n;
    while ((n = read(pipefd[0], chunk, sizeof(chunk))) != 0) {
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (len + (size_t)n + 1 > cap) {
            cap = (len + (size_t)n + 1) * 2;
            char *nb = realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
        memcpy(buf + len, chunk, (size_t)n);
        len += (size_t)n;
        buf[len] = '\0';
    }
    close(pipefd[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    *out_buf = buf;

    if (WIFEXITED(status))   return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
}

static void *local_worker_thread(void *arg) {
    local_worker_args_t *w = (local_worker_args_t *)arg;
    size_t succeeded = 0;
    size_t failed = 0;

    for (size_t i = 0; i < w->queue->count; i++) {
        cmd_item_t *item = &w->queue->items[i];

        emit_fmt(w, "[Line %zu] $ %s\n", item->line_num, item->command);

        double t0 = now_ms();
        int rc = run_shell_command(w->shell_path, item->command, &item->output);
        item->duration_ms = now_ms() - t0;
        item->exit_code = rc;
        item->had_error = (rc != 0);

        if (item->output && item->output[0] != '\0') {
            emit_text(w, item->output);
            if (item->output[strlen(item->output) - 1] != '\n') emit_text(w, "\n");
        }

        /* A failed line never stops the batch, we note it and carry on */
        if (item->had_error) {
            failed++;
            emit_fmt(w, "[Line %zu] -> ERROR (exit=%d, %.1f ms) [Continuing batch...]\n",
                     item->line_num, item->exit_code, item->duration_ms);
        } else {
            succeeded++;
            emit_fmt(w, "[Line %zu] -> OK (exit=0, %.1f ms)\n",
                     item->line_num, item->duration_ms);
        }
    }

    emit_text(w, "\n=== t-cmd Batch Summary ===\n");
    emit_fmt(w, "Total: %zu | Succeeded: %zu | Failed: %zu\n",
             w->queue->count, succeeded, failed);

    if (failed > 0) {
        emit_text(w, "Failed lines:\n");
        for (size_t i = 0; i < w->queue->count; i++) {
            cmd_item_t *item = &w->queue->items[i];
            if (item->had_error) {
                emit_fmt(w, "  - Line %zu (exit=%d): %s\n",
                         item->line_num, item->exit_code, item->command);
            }
        }
    }

    pthread_mutex_lock(&w->lock);
    w->finished = true;
    pthread_cond_signal(&w->done_cond);
    pthread_mutex_unlock(&w->lock);
    return NULL;
}

int worker_execute_local(cmd_queue_t *q, const char *shell_path,
                         worker_stream_cb_t stream_cb, void *cb_data) {
    local_worker_args_t args = {
        .queue = q,
        .shell_path = shell_path ? shell_path : "/bin/sh",
        .stream_cb = stream_cb,
        .cb_data = cb_data,
        .finished = false
    };
    pthread_mutex_init(&args.lock, NULL);
    pthread_cond_init(&args.done_cond, NULL);

    pthread_t tid;
    if (pthread_create(&tid, NULL, local_worker_thread, &args) != 0) {
        pthread_mutex_destroy(&args.lock);
        pthread_cond_destroy(&args.done_cond);
        return TCMD_ERR_IPC;
    }

    pthread_mutex_lock(&args.lock);
    while (!args.finished) pthread_cond_wait(&args.done_cond, &args.lock);
    pthread_mutex_unlock(&args.lock);

    pthread_join(tid, NULL);
    pthread_mutex_destroy(&args.lock);
    pthread_cond_destroy(&args.done_cond);

    for (size_t i = 0; i < q->count; i++) {
        if (q->items[i].had_error) return TCMD_ERR_BATCH_FAILED;
    }
    return TCMD_OK;
}

int worker_execute_network(cmd_queue_t *q, const tcmd_config_t *cfg) {
    const transport_ops_t *ops = transport_get_by_name(cfg->proto);
    if (!ops) {
        fprintf(stderr, "[t-cmd] Error: Unknown protocol '%s'\n", cfg->proto);
        return TCMD_ERR_PROTO_UNSUPPORTED;
    }

    transport_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.sock_fd = -1;
    snprintf(ctx.host, sizeof(ctx.host), "%s", cfg->host);
    ctx.port = cfg->port;
    ctx.delay_ms = cfg->delay_ms;
    ctx.verbose = cfg->verbose;

    printf("[t-cmd] Transport: %s | Target: %s:%d | Pacing: %dms\n",
           ops->name, cfg->host, cfg->port, cfg->delay_ms);
    fflush(stdout);

    int rc = ops->connect(&ctx, cfg->host, cfg->port);
    if (rc != TCMD_OK) return rc;

    rc = ops->authenticate(&ctx, cfg->user, cfg->pass);
    if (rc != TCMD_OK) {
        ops->disconnect(&ctx);
        return rc;
    }

    size_t clean = 0;
    size_t flagged = 0;

    for (size_t i = 0; i < q->count; i++) {
        cmd_item_t *item = &q->items[i];
        printf("[Line %zu] > %s\n", item->line_num, item->command);
        fflush(stdout);

        double t0 = now_ms();
        bool line_err = false;
        int exec_rc = ops->execute_line(&ctx, item->command, &item->output, &line_err);
        item->duration_ms = now_ms() - t0;

        if (item->output && item->output[0] != '\0') {
            printf("%s", item->output);
            if (item->output[strlen(item->output) - 1] != '\n') printf("\n");
        }

        if (exec_rc != TCMD_OK || line_err) {
            item->had_error = true;
            item->exit_code = (exec_rc != TCMD_OK) ? exec_rc : 1;
            flagged++;
            printf("[Line %zu] -> FLAGGED (%.1f ms) [Continuing batch...]\n",
                   item->line_num, item->duration_ms);
        } else {
            clean++;
        }
        fflush(stdout);
    }

    ops->disconnect(&ctx);

    printf("\n=== t-cmd Network Execution Summary ===\n");
    printf("Target: %s://%s:%d | Total: %zu | Clean: %zu | Flagged: %zu\n",
           ops->name, cfg->host, cfg->port, q->count, clean, flagged);

    if (flagged > 0) {
        printf("Flagged lines:\n");
        for (size_t i = 0; i < q->count; i++) {
            if (q->items[i].had_error) {
                printf("  - Line %zu: %s\n", q->items[i].line_num, q->items[i].command);
            }
        }
        return TCMD_ERR_BATCH_FAILED;
    }
    return TCMD_OK;
}
