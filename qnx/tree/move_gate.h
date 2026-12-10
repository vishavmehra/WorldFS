/* qnx/tree/move_gate.h -- what a move request may do in the world's current mode (pure; AT-N8,
 * filesystem-spec FS-47 and the design doc's mode table).
 *
 * A request in mode simulate, or a dry run in any mode, goes to the referee and the planner and
 * gets their verdict and plan back, and nothing more: no trajectory slot is published and no
 * execute request reaches wfs-ctrl, so no command reaches the arm driver. Only mode act runs a
 * move. Mode observe refuses a real move. Anything this function does not know is refused.
 */
#ifndef WFS_MOVE_GATE_H
#define WFS_MOVE_GATE_H

typedef enum {
    MOVE_GATE_REFUSE,      /* no judge, no plan: the mode forbids the request     */
    MOVE_GATE_PLAN_ONLY,   /* judge and plan; publish nothing; the arm stays put  */
    MOVE_GATE_RUN          /* judge, plan, execute, verify                        */
} move_gate_e;

/* mode is 0 observe, 1 simulate, 2 act (tree.h TREE_MODE_*, control_logic.h CMODE_*). dry_run is
 * a plan question (.wfs/plan, FS-47). stopped is the emergency-stop latch. A dry run is allowed
 * in every mode and while stopped; a stopped world refuses everything else. */
move_gate_e move_gate(int mode, int dry_run, int stopped);

#endif /* WFS_MOVE_GATE_H */
