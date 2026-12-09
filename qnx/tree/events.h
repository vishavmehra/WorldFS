/* qnx/tree/events.h -- one line of /world/.wfs/events (pure; docs/content.md section 7.1).
 *
 *   <HH:MM:SS.mmm> <kind> <subject> [<detail>]
 *
 * The line has no trailing newline: it goes into a logring as it is, and the glue adds "\n" when
 * it serves the line. Control bytes and bytes of 0x7F or above in subject and detail become '?':
 * an object name or a path must never end a line early or carry raw UTF-8 (log injection).
 */
#ifndef WFS_EVENTS_H
#define WFS_EVENTS_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    EV_APPEAR, EV_VANISH, EV_MOVED, EV_NUDGED, EV_RENAMED,
    EV_STATE, EV_MODE, EV_STOP, EV_CLEAR, EV_PROC, EV_REFUSED,
    EV_LOW,     /* a place fell below its .min (feature W4)                       */
    EV_SHORT,   /* a complete order lost an item (feature W3)                     */
    EV_COUNT
} event_kind_e;

/* "appear", "vanish", "moved", "nudged", "renamed", "state", "mode", "stop", "clear", "proc",
 * "refused", "low", "short". The last two are not in content.md 7.1 yet (filesystem-spec OP-7). */
const char *events_kind_word(event_kind_e kind);

/* Formats one line into buf (n bytes, NUL-terminated). ms_of_day is local time since midnight,
 * in milliseconds. subject is the first text after the kind, detail the optional rest; either
 * may be NULL or empty. Returns the length stored; a line too long for buf is cut, never
 * overrun. Returns 0 and writes "" for a bad kind or buffer. */
int events_format(char *buf, size_t n, uint32_t ms_of_day, event_kind_e kind,
                  const char *subject, const char *detail);

/* The refused event (FS-111, content.md 7.1): "<time> refused <path> <ERRNAME>", for example
 * "10:42:19.553 refused bench/motor EFBIG". err is the errno the caller got, a positive value;
 * the name comes from audit_errno_name, so one table serves the log and the events, and a value
 * outside it reads "E<number>". path is the refused request's path below /world with no leading
 * slash; it goes through the same cleaner as every subject (NULL or empty leaves it out).
 * Returns the length stored, or 0 and "" for err <= 0 or a bad buffer. */
int events_format_refused(char *buf, size_t n, uint32_t ms_of_day, int err, const char *path);

/* "0.04 m": the detail of a nudged event, metres to two decimals. */
int events_detail_nudge(char *buf, size_t n, double dist_m);

#endif /* WFS_EVENTS_H */
