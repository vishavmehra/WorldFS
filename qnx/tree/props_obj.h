/* qnx/tree/props_obj.h -- the property files of an object: .history and .image.jpg (pure).
 *
 * filesystem-spec 5.2, features C3 (undo reads .history) and C8 (thumbnails). Both are the
 * spec's two exceptions to "one line of text" (5.1): .history has many lines, .image.jpg is binary.
 *
 * .history is a fixed-size ring of text lines (qnx/common/logring.h), one ring per object, kept
 * by the tree; the caller owns the ring and its storage and serialises access. OP-6 bounds it at
 * the newest WFS_HISTORY_LINES lines (config.h).
 *
 * .image.jpg: the tree only serves bytes some producer made. Where they come from is a proposal
 * to wfs-eyes and wfs-scene, not built here. What the tree needs is a bound on the bytes and a
 * check before it trusts them: props_check_image, then props_read_image on each read.
 */
#ifndef WFS_PROPS_OBJ_H
#define WFS_PROPS_OBJ_H

#include <stddef.h>
#include <stdint.h>

#include "logring.h"
#include "config.h"

/* ---- .history ----------------------------------------------------------------------------- */

#define WFS_HISTORY_LINE_MAX    192  /* CONFIG-REQUEST: move to config.h; bytes per line with NUL */
#define WFS_HISTORY_PATH_MAX    72   /* CONFIG-REQUEST: move to config.h; characters per path     */

/* The 21-byte time and " -> " and " uid=" and ten digits leave room for two paths of
 * WFS_HISTORY_PATH_MAX and the NUL. */
_Static_assert(21 + 2 * WFS_HISTORY_PATH_MAX + 4 + 5 + 10 + 1 <= WFS_HISTORY_LINE_MAX,
               "a history line with two full paths fits its slot");

/* Bytes of storage for one object's ring: pass a buffer of this size to logring_init with
 * WFS_HISTORY_LINES and WFS_HISTORY_LINE_MAX. */
#define PROPS_HISTORY_STORE_BYTES  LOGRING_BYTES(WFS_HISTORY_LINES, WFS_HISTORY_LINE_MAX)

/* Largest text of .history: every line full, each with its newline, and the NUL. */
#define PROPS_HISTORY_TEXT_MAX     ((size_t)WFS_HISTORY_LINES * WFS_HISTORY_LINE_MAX + 1)

/* One move as a line without its newline:
 *   2026-12-14T10:22:31Z shelf/upper -> orders/1043 uid=1001
 * unix_s is UTC seconds since 1970 (below 0 reads as 0, past year 9999 as the last second of
 * 9999). src and dst are paths below /world with no leading slash. A byte below 0x21 or at 0x7F
 * or above in a path becomes '?', so a line never holds a newline. A path longer than
 * WFS_HISTORY_PATH_MAX keeps its end, after "...": the leaf is what a reader needs. Returns the
 * length, or -1 for a NULL or empty path, or a buffer too small for the longest line. */
int props_format_history_line(char *buf, size_t n, int64_t unix_s, const char *src,
                              const char *dst, uint32_t uid);

/* Formats the line and pushes it into the object's ring. Returns 0, or EINVAL on the same
 * conditions as props_format_history_line, or a ring that was never initialised. */
int props_push_history(logring_t *r, int64_t unix_s, const char *src, const char *dst,
                       uint32_t uid);

/* The file's text: every line the ring keeps, oldest first, newest last, each ending in '\n'.
 * An empty ring gives an empty file. Returns the length without the NUL, or -1 if buf is too
 * small (PROPS_HISTORY_TEXT_MAX always suffices). Take the text once per open (FS-75). */
int props_format_history(const logring_t *r, char *buf, size_t n);

/* ---- .image.jpg --------------------------------------------------------------------------- */

#define WFS_THUMB_MAX_BYTES     8192 /* CONFIG-REQUEST: move to config.h; bytes of one thumbnail */
#define WFS_THUMB_MAX_PX        128  /* CONFIG-REQUEST: move to config.h; width and height cap   */

/* Is d[0..n) a thumbnail the tree may serve? Returns 0, or EINVAL when it is empty, longer than
 * WFS_THUMB_MAX_BYTES, does not begin with a readable baseline JPEG header (qnx/eyes/jpeg.h),
 * is wider or taller than WFS_THUMB_MAX_PX, or does not end with the end-of-image marker. This
 * is a gate on bytes from another process, not a decode: the producer validates the scan. */
int props_check_image(const uint8_t *d, size_t n);

/* A read of the thumbnail at byte offset off: copies up to cap bytes into buf and returns how
 * many. 0 at or after the end. st_size of the file is n. */
size_t props_read_image(const uint8_t *d, size_t n, uint64_t off, uint8_t *buf, size_t cap);

#endif /* WFS_PROPS_OBJ_H */
