/* qnx/whatif/past.h -- /past: read-only snapshots of the scene, and the time words that name them
 * (feature P1-3; pure logic, no OS call, no allocation).
 *
 * The store is a ring of whole scene blocks in caller memory (declare one static in the process:
 * it is about 2.8 MB). The glue records a snapshot after each finished move and at a slow tick;
 * a snapshot whose arrangement equals the newest one is not stored again, so an idle afternoon
 * does not push the interesting history out. The oldest snapshot is overwritten when the ring is
 * full.
 *
 * /past/<time>/ shows the newest snapshot taken at or before <time>: "where was it at three?".
 * The directory names a listing shows are past_format_name() of each snapshot; any form that
 * past_parse_time() understands also resolves, as an automount would. Everything under /past is
 * read only: the glue answers every change with EROFS, as it does for a view (FS-89).
 *
 * Wall-clock seconds come in as arguments (int64_t, seconds since 1970-01-01 UTC) together with
 * the zone offset east of UTC in seconds, so this file reads no clock and has no time zone data.
 */
#ifndef WFS_PAST_H
#define WFS_PAST_H

#include <stddef.h>
#include <stdint.h>

#include "shm.h"

#define WFS_PAST_MAX         128    /* CONFIG-REQUEST: move to config.h. Snapshots kept. */
#define WFS_PAST_NAME_LEN    16     /* "YYYYMMDD-HHMMSS" and its NUL */

typedef struct {
    int64_t     t_s;      /* wall-clock seconds when the snapshot was taken */
    wfs_scene_t scene;    /* the scene as it was; seq is 0 */
} wfs_past_snap_t;

typedef struct {
    uint32_t        head;      /* slot the next snapshot goes to */
    uint32_t        count;     /* 0 .. WFS_PAST_MAX */
    wfs_past_snap_t snap[WFS_PAST_MAX];
} wfs_past_t;

#define PAST_NOT_STORED   0    /* past_record: same arrangement as the newest snapshot */
#define PAST_STORED       1    /* past_record: a new snapshot is in the ring */

void past_init(wfs_past_t *p);

/* Records sc as it is at wall-clock time t_s. Returns PAST_STORED, PAST_NOT_STORED, or -1 for a
 * NULL argument. Times never go backwards inside the ring: a t_s at or before the newest
 * snapshot's is taken as that snapshot's time, and a changed arrangement then replaces the newest
 * snapshot in place (two snapshots never share a name). */
int past_record(wfs_past_t *p, const wfs_scene_t *sc, int64_t t_s);

/* Same arrangement: the same places and the same objects, each with the same parent and name, and
 * each object within WFS_MOVE_THRESH_M of the same position. Timestamps, confidence, state and
 * the frame sequence are not part of it. This is what past_record compares. */
int past_same_arrangement(const wfs_scene_t *a, const wfs_scene_t *b);

uint32_t past_count(const wfs_past_t *p);

/* Snapshot i, 0 = oldest, or NULL when i is out of range. */
const wfs_past_snap_t *past_at(const wfs_past_t *p, uint32_t i);

/* The newest snapshot taken at or before t_s, or NULL when there is none (t_s is older than the
 * ring's oldest snapshot). */
const wfs_past_snap_t *past_find(const wfs_past_t *p, int64_t t_s);

/* Reads a time word. Forms, all in the zone tz_off_s:
 *   now                     the instant now_s
 *   -90s  -5m  -2h  -1d     that long before now_s
 *   15:30  15:30:12  9:05   today at that time (hour 1 or 2 digits)
 *   1530  153012            the same without colons (a name may not hold a colon on every OS)
 *   20261214-102231         a date and time, the form past_format_name() writes
 * A time later than now_s is refused, so "15:00" asked at ten in the morning is not today's.
 * Returns 0 and *t_s, or EINVAL (not a time word, a field out of range, in the future). */
int past_parse_time(const char *text, int64_t now_s, int32_t tz_off_s, int64_t *t_s);

/* "YYYYMMDD-HHMMSS" of t_s in the zone tz_off_s. Returns 15, or -1 if n < WFS_PAST_NAME_LEN or
 * out is NULL. */
int past_format_name(int64_t t_s, int32_t tz_off_s, char *out, size_t n);

#endif /* WFS_PAST_H */
