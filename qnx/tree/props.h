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

#include "perm_logic.h"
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
    int         operator_only;  /* 1: only an operator may write it (SEC-03) */
} prop_info_t;

/* The property whose name is name[0..len) (leading dot included), or NULL. */
const prop_info_t *props_find(const char *name, size_t len);

/* The entry for an id, or NULL. */
const prop_info_t *props_info(prop_id_e id);

/* The sentence for "why" when the owner is refused a write to .class or .fragile (SEC-03). */
#define PROPS_WHY_OPERATOR_ONLY \
    "The class and fragile of an object are set by the operator, because the site rules " \
    "depend on them.\n"

/* May this caller write property id of a node owned as *node? The one door for property writes:
 * 0, or EACCES. In this order: the property must be writable at all (FS-76); .class and
 * .fragile need an operator, so their owner is refused too (SEC-03; root and the operator group
 * count as operators); then the node's w bit must allow the caller (FS-43). On EACCES from the
 * operator rule, *why (if why is not NULL) is PROPS_WHY_OPERATOR_ONLY; on every other result
 * it is NULL. */
int props_check_write(prop_id_e id, const wfs_cred_t *cred, const perm_owner_t *node,
                      uint32_t operator_gid, const char **why);

/* Writes the text of property id for object o into buf (NUL-terminated). Returns the length
 * without the NUL, or -1 if the property is not formatted here (.history, .image.jpg,
 * .picklist, .status, .min) or buf is too small. now_ns is the scene clock, for .seen. */
int props_format(prop_id_e id, const wfs_object_t *o, uint64_t now_ns, char *buf, size_t n);

/* Words for the enums in shm.h. */
const char *props_shape_word(uint32_t shape);
const char *props_state_word(uint32_t state);

#endif /* WFS_PROPS_H */
