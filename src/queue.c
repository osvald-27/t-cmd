#include "queue.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void queue_init(cmd_queue_t *q) {
    q->items = NULL;
    q->count = 0;
    q->capacity = 0;
}

int queue_push(cmd_queue_t *q, size_t line_num, const char *command) {
    if (q->count == q->capacity) {
        size_t new_cap = (q->capacity == 0) ? 32 : q->capacity * 2;
        cmd_item_t *new_items = realloc(q->items, new_cap * sizeof(cmd_item_t));
        if (!new_items) return -1;
        q->items = new_items;
        q->capacity = new_cap;
    }

    cmd_item_t *item = &q->items[q->count];
    memset(item, 0, sizeof(*item));
    item->line_num = line_num;
    item->command = strdup(command);
    if (!item->command) return -1;
    q->count++;
    return 0;
}

int queue_load_file(cmd_queue_t *q, const char *filepath) {
    FILE *fp = fopen(filepath, "r");
    if (!fp) {
        fprintf(stderr, "[t-cmd] Error: Cannot open '%s': %s\n", filepath, strerror(errno));
        return -1;
    }

    char *line = NULL;
    size_t len = 0;
    ssize_t nread;
    size_t line_num = 0;

    while ((nread = getline(&line, &len, fp)) != -1) {
        line_num++;

        /* Windows edited files end in \r\n, a stray \r would break serial consoles */
        while (nread > 0 && (line[nread - 1] == '\n' || line[nread - 1] == '\r')) {
            line[--nread] = '\0';
        }

        char *start = line;
        while (*start && isspace((unsigned char)*start)) start++;

        if (*start == '\0' || *start == '#') continue;

        if (queue_push(q, line_num, start) != 0) {
            free(line);
            fclose(fp);
            return -1;
        }
    }

    free(line);
    fclose(fp);
    return 0;
}

void queue_free(cmd_queue_t *q) {
    if (!q) return;
    for (size_t i = 0; i < q->count; i++) {
        free(q->items[i].command);
        free(q->items[i].output);
    }
    free(q->items);
    q->items = NULL;
    q->count = 0;
    q->capacity = 0;
}
