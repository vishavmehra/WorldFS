/* qnx/tree/events.h -- one line of /world/.wfs/events (pure; docs/content.md section 7.1).
 *
 *   <HH:MM:SS.mmm> <kind> <subject> [<detail>]
 *
 * The line has no trailing newline: it goes into a logring as it is, and the glue adds "\n" when
 * it serves the line. Bytes below 0x20 and 0x7F in subject and detail become '?': an object name
 * or a path must never be able to end a line early (log injection).
 */
#ifndef WFS_EVENTS_H
#define WFS_EVENTS_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    EV_APPEAR, EV_VANISH, EV_MOVED, EV_NUDGED, EV_RENAMED,
    EV_STATE, EV_MODE, EV_STOP, EV_CLEAR, EV_PROC, EV_COUNT
} event_kind_e;

/* "appear", "vanish", "moved", "nudged", "renamed", "state", "mode", "stop", "clear", "proc". */
const char *events_kind_word(event_kind_e kind);

/* Formats one line into buf (n bytes, NUL-terminated). ms_of_day is local time since midnight,
 * in milliseconds. subject is the first text after the kind, detail the optional rest; either
 * may be NULL or empty. Returns the length stored; a line too long for buf is cut, never
 * overrun. Returns 0 and writes "" for a bad kind or buffer. */
int events_format(char *buf, size_t n, uint32_t ms_of_day, event_kind_e kind,
                  const char *subject, const char *detail);

/* "0.04 m": the detail of a nudged event, metres to two decimals. */
int events_detail_nudge(char *buf, size_t n, double dist_m);

#endif /* WFS_EVENTS_H */
