/* qnx/tree/props_actuate.h -- the ".door" and ".power" property files (pure; P1-6, P1-7).
 *
 * Kept apart from props.c so the properties of other lanes and these do not meet in one file.
 * The pattern is props.c's: a name table, a formatter that fills a caller buffer, one door for
 * write permission. A property here has a state that lives in the plant, not in the scene block,
 * so the formatter takes the state (referee/actuate.h) and not a wfs_object_t.
 *
 *   .door    on a container place   read: open | closed | moving      write: open | closed
 *   .power   on a place or object   read: on | off                    write: on | off
 *
 * Every read ends with one newline (FS-73). A write is the word, with at most one newline after
 * it: `echo open > cabinet/.door` sends "open\n". Anything else is EINVAL (FS-96): no other
 * case, no spaces, no "1" or "true". "moving" is a state the plant reports, never a command.
 *
 * Writing a door or a switch moves something in the world, so a write follows the mode and the
 * stop like a move does (modes: FS-3, FS-106; stop: ECANCELED) and then the node's w bit
 * (FS-43). A door that is already moving refuses a new command with EBUSY.
 */
#ifndef WFS_PROPS_ACTUATE_H
#define WFS_PROPS_ACTUATE_H

#include <stddef.h>
#include <stdint.h>

#include "perm_logic.h"
#include "../referee/actuate.h"

typedef enum {
    PROP_ACT_NONE = 0,
    PROP_ACT_DOOR,
    PROP_ACT_POWER,
    PROP_ACT_COUNT
} props_actuate_id_e;

#define PROP_ACT_ON_OBJECT 1u
#define PROP_ACT_ON_PLACE  2u

typedef struct {
    const char        *name;     /* with the leading dot            */
    props_actuate_id_e id;
    uint32_t           kind;     /* actuate_kind_e of its state     */
    unsigned           scope;    /* PROP_ACT_ON_OBJECT and/or _PLACE */
} props_actuate_info_t;

/* The property whose name is name[0..len) (leading dot included), or NULL. */
const props_actuate_info_t *props_actuate_find(const char *name, size_t len);

/* The entry for an id, or NULL. */
const props_actuate_info_t *props_actuate_info(props_actuate_id_e id);

/* Writes the text of the state into buf (NUL-terminated, newline at the end). Returns the length
 * without the NUL, or -1 when the id or the state is unknown or buf is too small. */
int props_actuate_format(props_actuate_id_e id, uint32_t state, char *buf, size_t n);

/* Reads what a write put in text[0..len): 0 and *state set to the new state, or EINVAL. */
int props_actuate_parse(props_actuate_id_e id, const char *text, size_t len, uint32_t *state);

/* What the tree knows about the world that decides whether a door may be worked. A zeroed
 * struct is observe, not stopped (FS-3). */
typedef struct {
    uint32_t act;       /* the world takes moves: mode simulate or act */
    uint32_t stopped;   /* the emergency stop is latched               */
} props_actuate_world_t;

/* The sentence for a write refused in observe mode, content.md 4.2 word for word. */
#define PROPS_ACT_WHY_OBSERVE "The mode is observe. Nothing moves in observe mode.\n"

/* May this caller write property id of a node owned as *node, whose present state is `current`?
 * 0, or: ECANCELED (the stop is latched), EROFS (observe), EACCES (no w bit), EBUSY (the door is
 * moving), EINVAL (a NULL argument or an unknown id). In that order. On EROFS, *why (if not
 * NULL) is PROPS_ACT_WHY_OBSERVE; on every other result it is NULL; the caller builds the
 * sentence for the stop with why_format_stopped(), which needs the time. */
int props_actuate_check_write(props_actuate_id_e id, const wfs_cred_t *cred,
                              const perm_owner_t *node, const props_actuate_world_t *world,
                              uint32_t current, const char **why);

#endif /* WFS_PROPS_ACTUATE_H */
