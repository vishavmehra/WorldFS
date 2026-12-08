/* qnx/common/logring.c -- fixed-size line ring (see logring.h). */
#include "logring.h"

#include <string.h>

static int usable(const logring_t *r) {
    return r != NULL && r->buf != NULL && r->lines >= 1 && r->line_max >= 2;
}

void logring_init(logring_t *r, char *storage, uint32_t lines, uint32_t line_max) {
    if (r == NULL) {
        return;
    }
    r->buf = storage;
    r->lines = lines;
    r->line_max = line_max;
    r->next_seq = 1;
}

uint64_t logring_push(logring_t *r, const char *line) {
    size_t n;
    char *slot;

    if (!usable(r) || line == NULL) {
        return 0;
    }
    slot = r->buf + (size_t)((r->next_seq - 1) % r->lines) * r->line_max;
    for (n = 0; n + 1 < r->line_max && line[n] != '\0'; n++) {
        slot[n] = line[n];
    }
    slot[n] = '\0';
    return r->next_seq++;
}

uint64_t logring_next(const logring_t *r) {
    return usable(r) ? r->next_seq : 1;
}

uint64_t logring_oldest(const logring_t *r) {
    if (!usable(r) || r->next_seq <= r->lines) {
        return 1;
    }
    return r->next_seq - r->lines;
}

uint32_t logring_count(const logring_t *r) {
    if (!usable(r)) {
        return 0;
    }
    return (uint32_t)(r->next_seq - logring_oldest(r));
}

int logring_get(const logring_t *r, uint64_t seq, char *out, size_t out_sz) {
    const char *slot;
    size_t n;

    if (!usable(r) || out == NULL || out_sz == 0 || seq == 0) {
        return LOGRING_E_ARG;
    }
    if (seq >= r->next_seq) {
        return LOGRING_FUTURE;
    }
    if (seq < logring_oldest(r)) {
        return LOGRING_GONE;
    }
    slot = r->buf + (size_t)((seq - 1) % r->lines) * r->line_max;
    n = strlen(slot);
    if (n + 1 > out_sz) {
        return LOGRING_E_ARG;
    }
    memcpy(out, slot, n + 1);
    return (int)n;
}
