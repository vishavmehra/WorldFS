/* qnx/referee/upright.h -- is an object upright now? (pure; for `keep <subject> upright`)
 *
 * The tilt is the angle between the object's up axis and the world's. An object turned upside
 * down is tilted by pi, so it is not upright. */
#ifndef WFS_UPRIGHT_H
#define WFS_UPRIGHT_H

/* q is (w, x, y, z), not necessarily unit length. Returns 1 when the tilt is at most
 * max_tilt_rad, else 0. A zero, infinite or NaN quaternion, or a NaN limit, returns 0: an
 * object whose attitude cannot be read is not shown to be upright (fails closed). */
int upright_ok(const double q[4], double max_tilt_rad);

#endif /* WFS_UPRIGHT_H */
