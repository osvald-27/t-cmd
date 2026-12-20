#ifndef QUEUE_H
#define QUEUE_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    size_t line_num;
    char  *command;
    int    exit_code;     /* 0 = fine, anything else = error code or protocol flag */
    char  *output;        /* stdout and stderr, grown as needed */
    double duration_ms;
    bool   had_error;
} cmd_item_t;

typedef struct {
    cmd_item_t *items;
    size_t count;
    size_t capacity;
} cmd_queue_t;

void queue_init(cmd_queue_t *q);
int  queue_push(cmd_queue_t *q, size_t line_num, const char *command);
int  queue_load_file(cmd_queue_t *q, const char *filepath);
void queue_free(cmd_queue_t *q);

#endif /* QUEUE_H */
