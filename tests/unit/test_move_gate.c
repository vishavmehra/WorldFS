// SOURCES: qnx/tree/move_gate.c
/* AT-N8: simulate and dry run reach the referee and the planner and never the arm. Only mode act
 * runs a move, and a move that runs is the only one that may publish a trajectory. */
#include "ut.h"
#include "../../qnx/tree/move_gate.h"

int main(void) {
    /* mode: 0 observe, 1 simulate, 2 act */
    for (int stopped = 0; stopped <= 1; stopped++) {
        for (int mode = 0; mode <= 2; mode++) {
            CHECK_EQ_INT(move_gate(mode, 1, stopped), MOVE_GATE_PLAN_ONLY);   /* dry run: always */
        }
    }
    CHECK_EQ_INT(move_gate(0, 0, 0), MOVE_GATE_REFUSE);          /* observe refuses */
    CHECK_EQ_INT(move_gate(1, 0, 0), MOVE_GATE_PLAN_ONLY);       /* simulate: the arm never moves */
    CHECK_EQ_INT(move_gate(2, 0, 0), MOVE_GATE_RUN);             /* act runs */
    for (int mode = 0; mode <= 2; mode++) {
        CHECK_EQ_INT(move_gate(mode, 0, 1), MOVE_GATE_REFUSE);   /* the stop wins over every mode */
    }
    CHECK_EQ_INT(move_gate(3, 0, 0), MOVE_GATE_REFUSE);          /* an unknown mode fails closed */
    CHECK_EQ_INT(move_gate(-1, 0, 0), MOVE_GATE_REFUSE);
    /* The only way to a running move is mode act, not stopped, not a dry run. */
    int runs = 0;
    for (int mode = -2; mode <= 5; mode++) {
        for (int dry = 0; dry <= 1; dry++) {
            for (int stopped = 0; stopped <= 1; stopped++) {
                if (move_gate(mode, dry, stopped) == MOVE_GATE_RUN) {
                    runs++;
                    CHECK(mode == 2 && dry == 0 && stopped == 0);
                }
            }
        }
    }
    CHECK_EQ_INT(runs, 1);
    return UT_DONE();
}
