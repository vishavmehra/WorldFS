/* qnx/tree/move_gate.c -- see move_gate.h (pure). */
#include "move_gate.h"

move_gate_e move_gate(int mode, int dry_run, int stopped) {
    if (dry_run) {
        return MOVE_GATE_PLAN_ONLY;
    }
    if (stopped) {
        return MOVE_GATE_REFUSE;
    }
    switch (mode) {
    case 1:  return MOVE_GATE_PLAN_ONLY;    /* simulate: the verdict and the plan, never motion */
    case 2:  return MOVE_GATE_RUN;          /* act */
    default: return MOVE_GATE_REFUSE;       /* observe, or a mode nobody defined: fail closed */
    }
}
