/* qnx/tree/props.h -- property dot-files: names and text formats (pure).
 *
 * Formats are a contract: docs/content.md section 5 (".pos", ".size", ".mass", ".class",
 * ".color", ".conf", ".fragile", ".state", ".seen"). Every file ends with one newline, with no
 * trailing space. The spec's other names are known here so the resolver can find them, and
 * ".pose" has the spec's own format; see the notes in props.c for what is not formatted.
 *
 * Callers pass the buffer; nothing is allocated.
 */
#ifndef WFS_PROPS_H
#define WFS_PROPS_H

#include <stddef.h>
#include <stdint.h>

#include "shm.h"

typedef enum {
    PROP_NONE = 0,
    PROP_POS,         /* content.md 5 */
    PROP_SIZE,
    PROP_MASS,
    PROP_CLASS,
    PROP_COLOR,
    PROP_CONF,
    PROP_FRAGILE,
    PROP_STATE,
    PROP_SEEN,
    PROP_POSE,        /* filesystem-spec 5.2 only */
    PROP_SHAPE,
    PROP_CONFIDENCE,
    PROP_HISTORY,
    PROP_IMAGE,
    PROP_PICKLIST,
    PROP_STATUS,
    PROP_MIN,
    PROP_COUNT
} prop_id_e;

#define PROP_ON_OBJECT 1u
#define PROP_ON_PLACE  2u

typedef struct {
    const char *name;     /* with the leading dot */
    prop_id_e   id;
    unsigned    scope;    /* PROP_ON_OBJECT or PROP_ON_PLACE */
    int         writable; /* filesystem-spec 5.2, before the permission check */
} prop_info_t;

/* The property whose name is name[0..len) (leading dot included), or NULL. */
const prop_info_t *props_find(const char *name, size_t len);

/* The entry for an id, or NULL. */
const prop_info_t *props_info(prop_id_e id);

/* Writes the text of property id for object o into buf (NUL-terminated). Returns the length
 * without the NUL, or -1 if the property is not formatted here (.history, .image.jpg,
 * .picklist, .status, .min) or buf is too small. now_ns is the scene clock, for .seen. */
int props_format(prop_id_e id, const wfs_object_t *o, uint64_t now_ns, char *buf, size_t n);

/* Nearest of eleven basic colour names for an RGB triple. */
const char *props_color_name(const uint8_t rgb[3]);

/* Words for the enums in shm.h. */
const char *props_shape_word(uint32_t shape);
const char *props_state_word(uint32_t state);

#endif /* WFS_PROPS_H */
