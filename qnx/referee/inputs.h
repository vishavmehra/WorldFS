/* qnx/referee/inputs.h -- can the numbers the checks measure with be read? (pure)
 *
 * `x > limit` is false for NaN, and fmin, fmax and a ?: pair drop a NaN operand, so an unreadable
 * number used to pass the check that compared it. The referee looks at them once, before any
 * check measures with them, and refuses if one cannot be read (ESTALE, "not settled yet").
 * One bad number in any object that is not lost refuses every move, so the tracker must never
 * publish a non-finite value. */
#ifndef WFS_INPUTS_H
#define WFS_INPUTS_H

#include "judge.h"

/* The name of the first thing whose numbers are not settled, else NULL. Not settled is:
 *   - the moved object, or a destination object, whose position variance is NaN, negative or over
 *     WFS_POSVAR_MAX_M2 (the old rule: only "over" was refused);
 *   - any object that is not lost, whose position, attitude, size or mass is NaN or infinite, or
 *     whose size or mass is negative: its mass is summed and its footprint blocks the placement,
 *     so one bad number anywhere in the scene would otherwise let a move through;
 *   - the destination place, whose pose, extent, opening or load limit is NaN or infinite, or
 *     whose extent, opening or load limit is negative.
 * j->obj and the destination must be set (check 2 sets them). */
const char *inputs_unsettled(const judge_t *j);

#endif /* WFS_INPUTS_H */
