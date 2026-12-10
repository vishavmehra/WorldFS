// SOURCES:
/* tests/unit/test_actuate_msg_adopt.c -- what happens when ipc.h takes the messages over.
 *
 * ipc.h is protected, so the layouts live in qnx/referee/actuate_msg.h behind
 * WFS_IPC_ACTUATE_DEFINED. This file plays ipc.h: it holds its own copy (the last field of the
 * command is named `reserved` here, so a use of it can only compile against this copy), defines
 * the macro, and then includes actuate_msg.h. If the guarded block did not drop out, the types
 * would be defined twice and this file would not compile; the size checks that stay behind then
 * hold ipc.h's copy to the same numbers. */
#include <stdint.h>

#include "../../qnx/referee/actuate.h"
#include "ipc.h"

#ifndef WFS_IPC_ACTUATE_DEFINED   /* ipc.h has not adopted the layouts yet: play it */
#define ADOPT_PLAYED_IPC
#define WFS_MSG_ACTUATE_CMD    (WFS_MSG_BASE + 0x42u)
#define WFS_MSG_ACTUATE_STATE  (WFS_MSG_BASE + 0x43u)

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t      target_id;
    uint32_t      kind;
    uint32_t      state;
    uint32_t      reserved;
} wfs_msg_actuate_cmd_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    int32_t       err;
    uint32_t      target_id;
    uint32_t      kind;
    uint32_t      state;
} wfs_msg_actuate_reply_t;

typedef struct {
    wfs_msg_hdr_t   hdr;
    wfs_actuators_t acts;
} wfs_msg_actuate_state_t;

#define WFS_IPC_ACTUATE_DEFINED
#endif   /* else the real ipc.h holds the copy, and the checks below hold it to the same numbers */
#include "../../qnx/referee/actuate_msg.h"

#ifdef ADOPT_PLAYED_IPC
#define SPARE reserved      /* only this file's copy has the field under this name */
#else
#define SPARE _pad0         /* the real ipc.h copy */
#endif
#include "ut.h"

int main(void) {
    wfs_msg_actuate_cmd_t c = { .SPARE = 0 };
    wfs_msg_actuate_reply_t r = { .err = 0 };
    wfs_msg_actuate_state_t s = { .acts = { .n = 0 } };
    CHECK_EQ_INT(sizeof c, 24);
    CHECK_EQ_INT(sizeof r, 24);
    CHECK_EQ_INT(sizeof s, 8 + 8 + 16 * ACTUATE_MAX);
    CHECK_EQ_INT(WFS_MSG_ACTUATE_CMD, 0x0442);
    CHECK_EQ_INT(WFS_MSG_ACTUATE_STATE, 0x0443);
    return UT_DONE();
}
