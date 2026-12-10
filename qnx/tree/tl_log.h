/* qnx/tree/tl_log.h -- the two things tl_log.c cannot do itself and main.c (glue) does: they need
 * the time zone and the user table, and tl_log.c stays a pure file (c_pure_files).
  */
#ifndef WFS_TL_LOG_H
#define WFS_TL_LOG_H

#include <stddef.h>
#include <stdint.h>

#include "audit.h"

/* Local civil time of a wall-clock stamp (ns since the epoch), its offset from UTC in
 * c->utc_off_min, and the milliseconds since local midnight. 0 on success, else -1 and the
 * epoch. */
int tree_civil_of(uint64_t t_ns, wfs_civil_t *c, uint32_t *ms_of_day);

/* The login name of uid, from the user table, into buf. 0, or -1 when there is none (the caller
 * then writes the number). */
int tree_user_name(uint32_t uid, char *buf, size_t cap);

/* The same for a group id, from the group table (the permission sentences name groups). */
int tree_group_name(uint32_t gid, char *buf, size_t cap);

#endif /* WFS_TL_LOG_H */
