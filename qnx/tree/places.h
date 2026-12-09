/* qnx/tree/places.h -- the places file: where the top-level places come from (pure; FS-4).
 *
 * The set of places is configuration, not perception: wfs-scene reads this file once at start
 * (`--places <file>`, /etc/worldfs.places in docs/env.template.md 4.1) and publishes the result
 * in the scene block, so the same file always gives the same places with the same ids, in the
 * same order (FS-4, FS-12). places_parse is a pure function of the text and the defaults.
 *
 *   # a comment line, or after white space at the end of a line
 *   place <name> <parent> <kind> key=value ...
 *
 *   <name>    an FS-6 name; not by-class or by-color (FS-5); unique within its parent
 *   <parent>  "-" for a top-level place, else the names from the top joined by "/" (shelf/upper);
 *             the parent must be declared on an EARLIER line
 *   <kind>    surface | container | zone   (a zone is a region of a surface: its parent is a
 *             surface or another zone, never "-" or a container). Zones come from mkdir; the
 *             file may hold them so they survive a restart (places_format writes them back).
 *   keys      x= y= z=   centre of the top surface in metres; z is its height     (required)
 *             w= d=      surface width and depth in metres, above 0                 (required)
 *             open=<w>,<d>,<h>   a container's opening, each above 0   (containers only, required)
 *             load=<kg>  load limit, 0 = unlimited (default 0)
 *             mode=<octal> uid=<n> gid=<n>   default: the caller's defaults
 *             id=<n>     pins the permanent id (default: 1 + the line's place number)
 *
 * Axis-aligned like everything else the scene holds (relations.h): the pose is a pure
 * translation, the quaternion is the identity. The file is untrusted text (SEC-84): a bad line,
 * a repeated name or id, an unknown key, more than WFS_MAX_PLACES places or a NUL byte refuses
 * the WHOLE file (fail closed; D-125: refused, never cut). A refused file never echoes its own
 * bytes into the message.
 */
#ifndef WFS_PLACES_H
#define WFS_PLACES_H

#include <stddef.h>
#include <stdint.h>

#include "shm.h"

#define WFS_PLACES_LINE_MAX 512   /* CONFIG-REQUEST: move to config.h (longest places-file line) */

typedef struct {
    uint32_t uid, gid, mode;      /* for a place whose line does not set them */
} places_defaults_t;

/* Parses text[0..len) into out[0..max). Returns the number of places (0 is a valid, empty
 * file), or -1 with one line in err ("line 7: the width is missing"; err may be NULL). def may
 * be NULL: root, group 0, mode 0775. At most WFS_MAX_PLACES are accepted even if max is larger. */
int places_parse(const char *text, size_t len, const places_defaults_t *def, wfs_place_t *out,
                 int max, char *err, size_t err_sz);

/* Writes the places in the file format, parents before children as places_parse needs them, one
 * line each, every number exactly (so places_parse(places_format(x)) gives x back). Returns the
 * length written, or -1 if it does not fit cap (cap includes the final NUL) or a parent chain is
 * broken. The input must list a parent before its children. */
int places_format(const wfs_place_t *places, int n, char *buf, size_t cap);

#endif /* WFS_PLACES_H */
