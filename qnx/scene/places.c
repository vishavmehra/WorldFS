/* qnx/scene/places.c -- the site's places file (env.template.md 4.1 `places_file`) as text.
 * Pure: io.c reads the bytes, this parses them. The line format is in scene.h.
 *
 * A file the site owns is still untrusted input: a line is parsed whole or skipped, a number that
 * is not finite is refused (a NaN pose would reach every reader of the scene block), and a line
 * longer than the buffer is skipped as one line, not read as two.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "scene.h"
#include "config.h"                                       /* WFS_GID_OPERATOR */

#define PLACES_LINE_MAX 256

static int all_finite(const wfs_place_t *p) {
    return isfinite(p->pose.p[0]) && isfinite(p->pose.p[1]) && isfinite(p->pose.p[2]) &&
           isfinite(p->extent[0]) && isfinite(p->extent[1]) && isfinite(p->load_limit_kg);
}

/* One line, without its newline, NUL-terminated. 1 when a place came out of it. */
static int parse_line(char *line, wfs_place_t *out) {
    char *hash = strchr(line, '#');
    if (hash != NULL) *hash = '\0';
    unsigned id, parent, container, zone;
    char name[WFS_NAME_LEN];
    wfs_place_t p;
    memset(&p, 0, sizeof p);
    int got = sscanf(line, "place %u %u %47s %lf %lf %lf %lf %lf %lf %u %u", &id, &parent, name,
                     &p.pose.p[0], &p.pose.p[1], &p.pose.p[2], &p.extent[0], &p.extent[1],
                     &p.load_limit_kg, &container, &zone);
    if (got != 11 || id == 0 || !all_finite(&p)) return 0;
    p.id = id;
    p.parent_id = parent;
    p.pose.q[0] = 1.0;                                    /* identity: surfaces are level */
    p.is_container = container != 0;
    p.is_zone = zone != 0;
    p.mode = WFS_SCENE_PLACE_MODE;
    p.gid = WFS_GID_OPERATOR;
    snprintf(p.name, sizeof p.name, "%s", name);
    *out = p;
    return 1;
}

int scene_places_parse(const char *text, size_t len, wfs_place_t *out, uint32_t cap) {
    uint32_t n = 0;
    size_t i = 0;
    while (i < len && n < cap) {
        size_t j = i;
        while (j < len && text[j] != '\n') j++;
        size_t ll = j - i;
        if (ll < PLACES_LINE_MAX) {                       /* a longer line is skipped whole */
            char line[PLACES_LINE_MAX];
            memcpy(line, text + i, ll);
            line[ll] = '\0';
            if (parse_line(line, &out[n])) n++;
        }
        i = j + 1;
    }
    return (int)n;
}
