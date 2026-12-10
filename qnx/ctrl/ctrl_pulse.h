/* qnx/ctrl/ctrl_pulse.h -- the one pulse code wfs-ctrl sends that ipc.h does not have yet.
 * UNVERIFIED DRAFT. Included by wfs-ctrl (loop.h) and wfs-safety (main.c) and nothing else.
 */
#ifndef WFS_CTRL_PULSE_H
#define WFS_CTRL_PULSE_H

/* ctrl -> safety: "I have no safe command to send" (law_compute returned 2: bad input and no
 * previous command to repeat). wfs-ctrl sends nothing to the arm that tick and raises this
 * instead; wfs-safety owns the stop. value = the tick.
 * CONFIG-REQUEST: move to ipc.h next to WFS_PULSE_HEARTBEAT (ipc.h is protected and is not
 * edited on this branch). 6 is the next free code after WFS_PULSE_HOLD (5). */
#define WFS_PULSE_CTRL_FAULT  6

#endif /* WFS_CTRL_PULSE_H */
