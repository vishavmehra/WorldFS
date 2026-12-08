/* qnx/common/logring.h -- a fixed-size ring of text lines (pure).
 *
 * Keeps the newest `lines` lines; pushing into a full ring overwrites the oldest. Every line
 * gets a sequence number that only grows, so a slow reader can tell "my line was overwritten"
 * from "no new line yet". Used for /world/.wfs/events (WFS_EVENT_RING lines) and for each
 * object's .history (WFS_HISTORY_LINES lines).
 *
 * The storage belongs to the caller: lines * line_max bytes, any lifetime. Nothing is allocated
 * and there is no lock; the caller serialises access. A line is stored without its newline.
 */
#ifndef WFS_LOGRING_H
#define WFS_LOGRING_H

#include <stddef.h>
#include <stdint.h>

/* Storage bytes needed for a ring. */
#define LOGRING_BYTES(lines, line_max) ((size_t)(lines) * (size_t)(line_max))

#define LOGRING_GONE    (-1)   /* the line was overwritten: resume at logring_oldest()   */
#define LOGRING_FUTURE  (-2)   /* not written yet                                         */
#define LOGRING_E_ARG   (-3)   /* bad argument, or out too small for the line             */

typedef struct {
    char    *buf;              /* lines * line_max bytes, caller's                       */
    uint32_t lines;
    uint32_t line_max;         /* bytes per line including the NUL                       */
    uint64_t next_seq;         /* sequence number the next push gets; the first is 1     */
} logring_t;

/* lines >= 1 and line_max >= 2 or the ring stays unusable (every call then fails safely). */
void logring_init(logring_t *r, char *storage, uint32_t lines, uint32_t line_max);

/* Stores line (cut to line_max-1 bytes). Returns its sequence number, 0 on bad arguments. */
uint64_t logring_push(logring_t *r, const char *line);

uint64_t logring_next(const logring_t *r);      /* sequence number the next push will get */
uint64_t logring_oldest(const logring_t *r);    /* oldest kept; == next when empty        */
uint32_t logring_count(const logring_t *r);     /* lines kept                             */

/* Copies line number seq into out. Returns its length, or LOGRING_GONE, LOGRING_FUTURE,
 * LOGRING_E_ARG. Read from logring_oldest() up to logring_next()-1 to get the ring in order. */
int logring_get(const logring_t *r, uint64_t seq, char *out, size_t out_sz);

#endif /* WFS_LOGRING_H */
