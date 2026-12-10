// SOURCES:
/* tests/unit/test_common_layout.c -- layout, version and ordering checks for qnx/common.
 * Mirrors every _Static_assert at run time, so a failure names the struct and the numbers. */
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "prio.h"
#include "shm.h"
#include "ipc.h"
#include "ut.h"

static void test_sizes(void) {
    CHECK_EQ_INT(sizeof(wfs_pose_t), 56);
    CHECK_EQ_INT(sizeof(wfs_object_t), 256);
    CHECK_EQ_INT(sizeof(wfs_place_t), 184);
    CHECK_EQ_INT(sizeof(wfs_scene_t), 22296);
    CHECK_EQ_INT(sizeof(wfs_traj_sample_t), 176);
    CHECK_EQ_INT(sizeof(wfs_traj_slot_t), 7040024);
    CHECK_EQ_INT(sizeof(wfs_traj_buf_t), 14080056);

    CHECK_EQ_INT(sizeof(wfs_msg_hdr_t), 8);
    CHECK_EQ_INT(sizeof(wfs_msg_status_t), 16);
    CHECK_EQ_INT(sizeof(wfs_msg_judge_req_t), 88);   /* v2: flags, job, caller, stop */
    CHECK_EQ_INT(sizeof(wfs_msg_judge_reply_t), 352);
    CHECK_EQ_INT(sizeof(wfs_msg_plan_req_t), 88);
    CHECK_EQ_INT(sizeof(wfs_msg_plan_reply_t), 288);
    CHECK_EQ_INT(sizeof(wfs_msg_exec_req_t), 16);
    CHECK_EQ_INT(sizeof(wfs_msg_verify_req_t), 72);
    CHECK_EQ_INT(sizeof(wfs_msg_verify_reply_t), 72);
    CHECK_EQ_INT(sizeof(wfs_msg_rename_req_t), 64);
    CHECK_EQ_INT(sizeof(wfs_msg_setattr_req_t), 32);
    CHECK_EQ_INT(sizeof(wfs_msg_rules_reload_req_t), 16);
    CHECK_EQ_INT(sizeof(wfs_msg_rules_reload_reply_t), 24);
    CHECK_EQ_INT(sizeof(wfs_msg_estop_req_t), 56);
    CHECK_EQ_INT(sizeof(wfs_msg_estop_reply_t), 16);
    CHECK_EQ_INT(sizeof(wfs_arm_state_t), 192);
    CHECK_EQ_INT(sizeof(wfs_arm_cmd_t), 88);
    CHECK_EQ_INT(sizeof(wfs_frame_hdr_t), 104);

    /* technical-doc 3.3 budget: the scene block stays under 24 KB */
    CHECK(sizeof(wfs_scene_t) < 24 * 1024);
}

static void test_versions(void) {
    CHECK_EQ_INT(WFS_SCENE_VERSION, 3);   /* 3: WFS_CLASS_LEN 36; 2: wfs_object_t.height_unknown */
    CHECK_EQ_INT(WFS_IPC_VERSION, 2);     /* 2: wfs_msg_judge_req_t grew to 88 bytes */
}

static void test_priority_order(void) {
    CHECK(WFS_PRIO_SAFETY > WFS_PRIO_ARMDRV);
    CHECK(WFS_PRIO_ARMDRV > WFS_PRIO_CTRL);
    CHECK(WFS_PRIO_CTRL > WFS_PRIO_TREE);
    CHECK(WFS_PRIO_TREE > WFS_PRIO_REFEREE);
    CHECK(WFS_PRIO_REFEREE > WFS_PRIO_PLAN);
    CHECK(WFS_PRIO_PLAN > WFS_PRIO_SCENE);
    CHECK(WFS_PRIO_SCENE > WFS_PRIO_EYES);
    CHECK(WFS_PRIO_EYES > WFS_PRIO_ASK);
}

static void test_msg_codes(void) {
    const unsigned codes[] = {
        WFS_MSG_JUDGE_REQ, WFS_MSG_PLAN_REQ, WFS_MSG_EXEC_REQ, WFS_MSG_VERIFY_REQ,
        WFS_MSG_RULES_RELOAD, WFS_MSG_ESTOP, WFS_MSG_RENAME_REQ, WFS_MSG_SETATTR_REQ,
        WFS_MSG_ARM_STATE, WFS_MSG_ARM_CMD,
    };
    size_t n = sizeof codes / sizeof codes[0];
    for (size_t i = 0; i < n; i++) {
        CHECK((codes[i] & WFS_MSG_REPLY_BIT) == 0);
        CHECK(codes[i] <= 0xFFFFu);              /* must fit hdr.type */
        for (size_t j = i + 1; j < n; j++) {
            CHECK(codes[i] != codes[j]);
        }
    }
}

static void test_hdr(void) {
    wfs_msg_hdr_t h;
    memset(&h, 0, sizeof h);
    wfs_hdr_init(&h, WFS_MSG_JUDGE_REQ, 42);
    CHECK_EQ_INT(h.req_id, 42);
    CHECK(wfs_hdr_ok(&h, WFS_MSG_JUDGE_REQ));
    CHECK(!wfs_hdr_ok(&h, WFS_MSG_PLAN_REQ));
    h.version = (uint16_t)(WFS_IPC_VERSION + 1);
    CHECK(!wfs_hdr_ok(&h, WFS_MSG_JUDGE_REQ));
}

static void test_frame_magic(void) {
    uint32_t m = WFS_FRAME_MAGIC;
    char b[4];
    memcpy(b, &m, 4);   /* both targets (x86_64, aarch64le) are little-endian */
    CHECK(memcmp(b, "WFSF", 4) == 0);
}

static void test_arm_limits(void) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        CHECK(WFS_ARM_Q_MIN[i] < WFS_ARM_Q_MAX[i]);
    }
}

int main(void) {
    test_sizes();
    test_versions();
    test_priority_order();
    test_msg_codes();
    test_hdr();
    test_frame_magic();
    test_arm_limits();
    return UT_DONE();
}
