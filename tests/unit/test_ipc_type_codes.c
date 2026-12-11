// SOURCES:
/* tests/unit/test_ipc_type_codes.c -- no two messages share a type code, and no pulse shares a
 * code with another pulse.
 *
 * Imagination and actuate had both been given 0x42 and 0x43 while their layouts lived in module
 * headers; nothing noticed because the two never met in one translation unit. This file includes
 * all three headers, so it holds whether or not ipc.h has taken the layouts over. */
#include <stdint.h>

#include "../../qnx/imagine/imagine.h"
#include "../../qnx/referee/actuate_msg.h"
#include "ipc.h"
#include "ut.h"

#include "../../qnx/ctrl/ctrl_pulse.h"

int main(void) {
    const unsigned msg[] = {
        WFS_MSG_JUDGE_REQ, WFS_MSG_PLAN_REQ, WFS_MSG_EXEC_REQ, WFS_MSG_VERIFY_REQ,
        WFS_MSG_RULES_RELOAD, WFS_MSG_ESTOP, WFS_MSG_RENAME_REQ, WFS_MSG_SETATTR_REQ,
        WFS_MSG_ARM_STATE, WFS_MSG_ARM_CMD, WFS_MSG_ACTUATE_CMD, WFS_MSG_ACTUATE_STATE,
        WFS_MSG_IMAGINE_REQ, WFS_MSG_IMAGINE_REPLY };
    const size_t n = sizeof msg / sizeof msg[0];
    for (size_t i = 0; i < n; i++) {
        CHECK((msg[i] & WFS_MSG_REPLY_BIT) == 0);
        CHECK(msg[i] >= WFS_MSG_BASE);
        for (size_t j = i + 1; j < n; j++) {
            CHECK(msg[i] != msg[j]);
        }
    }
    CHECK_EQ_INT(WFS_MSG_ACTUATE_CMD, 0x0442);
    CHECK_EQ_INT(WFS_MSG_ACTUATE_STATE, 0x0443);
    CHECK_EQ_INT(WFS_MSG_IMAGINE_REQ, 0x0444);
    CHECK_EQ_INT(WFS_MSG_IMAGINE_REPLY, 0x0445);

    const int pulse[] = {
        WFS_PULSE_TICK, WFS_PULSE_HEARTBEAT, WFS_PULSE_FRAME, WFS_PULSE_EXEC_DONE,
        WFS_PULSE_HOLD, WFS_PULSE_CTRL_FAULT };
    const size_t np = sizeof pulse / sizeof pulse[0];
    for (size_t i = 0; i < np; i++) {
        for (size_t j = i + 1; j < np; j++) {
            CHECK(pulse[i] != pulse[j]);
        }
    }
    CHECK_EQ_INT(WFS_PULSE_CTRL_FAULT, 6);
    return UT_DONE();
}
