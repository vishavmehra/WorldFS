/* qnx/referee/actuate.h -- doors and switches in the referee's judgement (pure; P1-6, P1-7).
 *
 * A cabinet has a door (".door": open, closed, moving). A lamp or a machine has a switch
 * (".power": on, off). The state is not in the scene block (shm.h is frozen); the plant reports
 * it and the tree hands the referee a copy in a wfs_actuators_t. A zeroed table means "nothing
 * has a door or a switch", so a scene without actuators judges exactly as before.
 *
 * What the referee does with it (PROPOSED, see the lane report):
 *   - A move out of, or into, a place whose door is closed or moving is refused: EBUSY from the
 *     availability check (check 5). EBUSY is "not available now, and writing .door changes
 *     that"; spec 8.1 has no row for a closed door.
 *   - A move out of, or into, a place whose switch is on is refused the same way: a running
 *     machine takes no hands in its bay.
 * Both walk the chain of parents, so a gear inside a tote inside a closed cabinet is out of
 * reach as well.
 *
 * The check is added without editing checks.c: actuate_judge_move() runs referee_judge() and
 * then, only if no check up to number 5 has already refused, applies this one in its place in
 * the fixed order (FS-110). The sentences are PLACEHOLDERs: content.md 4.2 has no row for them.
 *
 * No QNX call, no allocation, no printf of the real-time kind.
 */
#ifndef WFS_ACTUATE_H
#define WFS_ACTUATE_H

#include <stddef.h>
#include <stdint.h>

#include "checks.h"
#include "ipc.h"
#include "shm.h"

/* How far up the chain of parents the check looks. */
#define ACTUATE_DEPTH_MAX  8    /* CONFIG-REQUEST: move to config.h */

typedef enum {
    ACTUATE_KIND_NONE  = 0,
    ACTUATE_KIND_DOOR  = 1,    /* state is actuate_door_e  */
    ACTUATE_KIND_POWER = 2     /* state is actuate_power_e */
} actuate_kind_e;

typedef enum {
    ACTUATE_DOOR_CLOSED = 0,
    ACTUATE_DOOR_OPEN   = 1,
    ACTUATE_DOOR_MOVING = 2    /* between the two stops; read only, never written */
} actuate_door_e;

typedef enum {
    ACTUATE_POWER_OFF = 0,
    ACTUATE_POWER_ON  = 1
} actuate_power_e;

/* One state of one place or object, and the table of them. IPC-REQUEST: the plant sends the table
 * to wfs-tree, which sends it on to the referee (actuate_msg.h). Fixed width, no pointers,
 * padding written out. The block is guarded the way actuate_msg.h's is: when ipc.h takes the
 * table over it defines WFS_IPC_ACTUATORS_DEFINED after its own copy (and ACTUATE_MAX, which
 * then comes from config.h), and this copy drops out. */
#ifndef WFS_IPC_ACTUATORS_DEFINED
#define WFS_IPC_ACTUATORS_DEFINED

/* Entries of one actuator table. */
#define ACTUATE_MAX        32   /* CONFIG-REQUEST: move to config.h */

typedef struct {
    uint32_t target_id;        /* id of the place or object that has the door or the switch */
    uint32_t kind;             /* actuate_kind_e                                             */
    uint32_t state;            /* actuate_door_e or actuate_power_e, by kind                 */
    uint32_t _pad0;
} wfs_actuator_t;

typedef struct {
    uint32_t       n;          /* entries in use, at most ACTUATE_MAX                        */
    uint32_t       _pad0;
    wfs_actuator_t a[ACTUATE_MAX];
} wfs_actuators_t;

#endif /* WFS_IPC_ACTUATORS_DEFINED */

_Static_assert(sizeof(wfs_actuator_t) == 16, "wfs_actuator_t size");
_Static_assert(sizeof(wfs_actuators_t) == 8 + 16 * ACTUATE_MAX, "wfs_actuators_t size");

/* The state of kind on target_id, or -1 when the table has no such entry (or acts is NULL).
 * A count above ACTUATE_MAX is a damaged table: it is read as ACTUATE_MAX entries. */
int actuate_find_state(const wfs_actuators_t *acts, uint32_t target_id, uint32_t kind);

/* Is a table that came from another process fit to use? 0, or EBADMSG: a count above ACTUATE_MAX,
 * or a row with no target, an unknown kind, or a state its kind does not have. Rows from n up are
 * not looked at. (A zeroed table is fine: it says nothing has a door or a switch.) */
int actuate_table_check(const wfs_actuators_t *acts);

/* Sets the state, adding the entry when it is new. 0, EINVAL (NULL, unknown kind, a state the
 * kind does not have, target 0) or ENOSPC (the table is full). */
int actuate_set_state(wfs_actuators_t *acts, uint32_t target_id, uint32_t kind, uint32_t state);

/* Judges moving object_id into dst_id against the doors and switches. 0 when nothing in the
 * way, else EBUSY. On EBUSY: *blocker_id (if not NULL) is the place or object that has the
 * closed door, the moving door or the running switch, and why (if len > 0) holds the sentence.
 * The source is checked first, then the destination, each from the nearest parent upward.
 * A scene or object that is missing is not this check's business: it returns 0. */
int actuate_check_move(const wfs_scene_t *scene, const wfs_actuators_t *acts, uint32_t object_id,
                       uint32_t dst_id, uint32_t *blocker_id, char *why, size_t len);

/* referee_judge() with the door and switch check in its place (number 5, after the checks that
 * come before it and ahead of the ones that come after). Same arguments and result as
 * referee_judge(), plus acts, which may be NULL (then it IS referee_judge()). */
int actuate_judge_move(const wfs_scene_t *scene, const referee_request_t *request,
                       uint64_t now_ns, const wfs_rules_t *rules, placement_grid_t *grid,
                       const wfs_actuators_t *acts, referee_verdict_t *v);

/* The three sentences, written into buf (at least WFS_WHY_LEN is plenty). Each ends with a full
 * stop and one newline and returns the length, or -1 for a NULL buf or len 0. path is the tree
 * name without /world/. PLACEHOLDER: content.md 4.2 has no rows for these. */
int actuate_format_closed(char *buf, size_t len, const char *path);
int actuate_format_moving(char *buf, size_t len, const char *path);
int actuate_format_running(char *buf, size_t len, const char *path);

#endif /* WFS_ACTUATE_H */
