#include "transport.h"

#include <string.h>

/* To add a protocol: write its transport_ops_t, declare it in transport.h, add it here. */
static const transport_ops_t *const registered_transports[] = {
    &telnet_transport_ops,
    &http_transport_ops,
    &https_transport_ops,
    NULL
};

const transport_ops_t *transport_get_by_name(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; registered_transports[i] != NULL; i++) {
        if (strcmp(registered_transports[i]->name, name) == 0) return registered_transports[i];
    }
    return NULL;
}
