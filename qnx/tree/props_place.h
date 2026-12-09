/* qnx/tree/props_place.h -- the property files of a place: .picklist, .status, .min (pure).
 *
 * filesystem-spec 5.2, features W1 (orders as directories), W3 (camera-checked orders) and W4
 * (low-stock events). A tote under /world/orders is a place; so is a stock place with a .min.
 * Which places show these files is the resolver's call: this module only formats, validates
 * writes and keeps the two latches below.
 *
 * Callers pass every buffer and the scene snapshot; nothing is allocated, nothing is global.
 * The scene must be a consistent copy (the seqlock read is the caller's job).
 *
 * Writes replace the whole file. A shell redirect truncates, then writes, so the glue collects
 * the bytes until close and hands them over once. A refused write leaves the state untouched.
 * Refusals are EINVAL (filesystem-spec 8.1: "malformed control write"); who may write at all is
 * props_check_write in props.h. content.md 4.2 has no sentence for a malformed property write,
 * so there is no "why" text here.
 */
#ifndef WFS_PROPS_PLACE_H
#define WFS_PROPS_PLACE_H

#include <stddef.h>
#include <stdint.h>

#include "shm.h"

/* ---- Limits ------------------------------------------------------------------------------- */

#define WFS_PICKLIST_LINES_MAX  16   /* CONFIG-REQUEST: move to config.h */
/* One class per line: at most WFS_LABEL_MAX characters plus the newline. */
#define WFS_PICKLIST_BYTES_MAX  (WFS_PICKLIST_LINES_MAX * (WFS_LABEL_MAX + 1))
/* A count of objects in a place cannot exceed what the scene block holds. */
#define WFS_STOCK_MIN_MAX       WFS_MAX_OBJECTS

/* ---- Events ------------------------------------------------------------------------------- */

typedef enum {
    PROPS_EV_NONE = 0,
    PROPS_EV_LOW,     /* a place with a .min fell below it (W4)          */
    PROPS_EV_SHORT    /* a complete order lost an item (W3)              */
} props_event_e;

/* One line of /world/.wfs/events for LOW or SHORT: "<HH:MM:SS.mmm> low <subject>" or "... short
 * <subject>", no newline, the same text rules as events_format (control bytes and bytes of 0x7F
 * or above in subject become '?'). subject is the place's path below /world with no leading
 * slash, for example "shelf/bolts" or "orders/1043". Returns the length stored, or 0 and "" for
 * PROPS_EV_NONE or a bad buffer. This is events_format with EV_LOW or EV_SHORT; content.md 7.1
 * has no row for these kinds yet (filesystem-spec OP-7). */
int props_format_event(char *buf, size_t n, uint32_t ms_of_day, props_event_e ev,
                       const char *subject);

/* Objects whose parent is place_id and that are not lost: what is in the place. */
uint32_t props_count_in_place(const wfs_scene_t *s, uint32_t place_id);

/* ---- .picklist and .status ---------------------------------------------------------------- */

typedef enum { ORDER_OPEN = 0, ORDER_COMPLETE, ORDER_SHORT } wfs_order_status_e;

typedef struct {
    char     text[WFS_PICKLIST_BYTES_MAX + 1];  /* normalised: one class per line, each with '\n' */
    uint32_t len;                               /* bytes of text                                  */
    uint32_t lines;                             /* classes, repeats counted                       */
    uint8_t  was_complete;                      /* latch: the tote has met its list at least once */
    uint8_t  short_sent;                        /* the SHORT event for this shortfall was raised  */
    uint8_t  _pad[2];
} wfs_order_t;

void props_init_order(wfs_order_t *o);          /* empty list, no latch */

/* Replaces the pick list with the text of a write. Each line is one class, written exactly as the
 * classes are made (lower case a-z 0-9 and single hyphens, at most WFS_LABEL_MAX characters, see
 * sanitize_label): a line that is not is refused, not repaired, because a pick list that quietly
 * never matches would keep an order open for ever. Empty lines are skipped and the last line may
 * lack its newline. A class listed twice means two of it. Returns 0, or EINVAL for: a NULL o, a
 * NULL data with len > 0, more than WFS_PICKLIST_BYTES_MAX bytes, more than WFS_PICKLIST_LINES_MAX
 * classes, or a malformed class. len 0 empties the list. Writing a different list clears the
 * latch; writing the same list again leaves it. */
int props_write_picklist(wfs_order_t *o, const char *data, size_t len);

/* The file's text: the normalised list. Returns its length, or -1 if buf is too small. */
int props_format_picklist(const wfs_order_t *o, char *buf, size_t n);

/* Compares the tote with its list and returns the status word's id in *status (if not NULL):
 *   complete  every class is in the tote, as often as listed (extra objects are ignored, W3);
 *   short     the tote was complete and no longer is (a mismatch after a match);
 *   open      anything else, an empty list included (nothing to check is not "complete").
 * Returns PROPS_EV_SHORT exactly once per shortfall: on the call that first sees it. So call it
 * on every scene change, not only when .status is read, or a loss between two reads is seen as
 * "open"; a read may call it too, as a second call changes nothing. */
props_event_e props_update_order(wfs_order_t *o, const wfs_scene_t *s, uint32_t place_id,
                                 wfs_order_status_e *status);

/* "open\n", "complete\n" or "short\n". Returns the length, or -1 if buf is too small. */
int props_format_status(wfs_order_status_e status, char *buf, size_t n);

/* ---- .min --------------------------------------------------------------------------------- */

typedef struct {
    uint32_t min;     /* 0: no threshold                                  */
    uint8_t  low;     /* latch: the place is below min and LOW was raised */
    uint8_t  _pad[3];
} wfs_stock_t;

void props_init_stock(wfs_stock_t *k);

/* Sets the threshold from a write: decimal digits and one optional trailing newline, 0 to
 * WFS_STOCK_MIN_MAX. 0 switches the alert off. Returns 0, or EINVAL for a NULL k, an empty write,
 * a sign, a space, a second line, an out-of-range value. The latch is not touched: the next
 * props_update_stock decides from the count. */
int props_write_min(wfs_stock_t *k, const char *data, size_t len);

/* "<count>\n". Returns the length, or -1 if buf is too small. */
int props_format_min(const wfs_stock_t *k, char *buf, size_t n);

/* Counts the place and returns PROPS_EV_LOW exactly once per crossing: when the count falls below
 * min after having been at or above it (or on the first call, if it starts below). It re-arms
 * when the count is at or above min again. Reading does not matter: call it on each scene change
 * and the result is the event to emit, or PROPS_EV_NONE. */
props_event_e props_update_stock(wfs_stock_t *k, const wfs_scene_t *s, uint32_t place_id);

#endif /* WFS_PROPS_PLACE_H */
