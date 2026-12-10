// SOURCES:
/* tests/unit/test_actuate_msg.c -- the proposed door and switch messages
 * (qnx/referee/actuate_msg.h): type codes, sizes and offsets. The host plant
 * (host/plant/actuate_cmd.py) packs the same bytes with struct formats;
 * tests/py/test_actuate_cmd.py compares those with this header's numbers. */
#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "../../qnx/referee/actuate_msg.h"
#include "ut.h"

static void test_codes(void) {
    CHECK_EQ_INT(WFS_MSG_ACTUATE_CMD, 0x0442);
    CHECK_EQ_INT(WFS_MSG_ACTUATE_STATE, 0x0443);
    /* No clash with the codes ipc.h already hands out, and neither carries the reply bit. */
    const unsigned taken[] = { WFS_MSG_JUDGE_REQ, WFS_MSG_PLAN_REQ, WFS_MSG_EXEC_REQ,
                               WFS_MSG_VERIFY_REQ, WFS_MSG_RULES_RELOAD, WFS_MSG_ESTOP,
                               WFS_MSG_RENAME_REQ, WFS_MSG_SETATTR_REQ, WFS_MSG_ARM_STATE,
                               WFS_MSG_ARM_CMD };
    for (size_t i = 0; i < sizeof taken / sizeof taken[0]; i++) {
        CHECK(taken[i] != WFS_MSG_ACTUATE_CMD);
        CHECK(taken[i] != WFS_MSG_ACTUATE_STATE);
    }
    CHECK((WFS_MSG_ACTUATE_CMD & WFS_MSG_REPLY_BIT) == 0);
    CHECK((WFS_MSG_ACTUATE_STATE & WFS_MSG_REPLY_BIT) == 0);
    CHECK((WFS_MSG_ACTUATE_CMD | WFS_MSG_REPLY_BIT) != WFS_MSG_ACTUATE_STATE);
}

static void test_sizes_and_offsets(void) {
    CHECK_EQ_INT(sizeof(wfs_msg_actuate_cmd_t), 24);
    CHECK_EQ_INT(sizeof(wfs_msg_actuate_reply_t), 24);
    CHECK_EQ_INT(sizeof(wfs_msg_actuate_state_t), 8 + 8 + 16 * ACTUATE_MAX);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_cmd_t, hdr), 0);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_cmd_t, target_id), 8);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_cmd_t, kind), 12);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_cmd_t, state), 16);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_cmd_t, _pad0), 20);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_reply_t, err), 8);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_reply_t, target_id), 12);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_reply_t, kind), 16);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_reply_t, state), 20);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_state_t, acts), 8);
    CHECK_EQ_INT(offsetof(wfs_msg_actuate_state_t, acts.a[1].state),
                 8 + 8 + 1 * 16 + 8);
}

/* The header comes first, the whole table follows, and the bytes are little endian (x86_64 and
 * aarch64le, the two targets). */
static void test_bytes(void) {
    wfs_msg_actuate_cmd_t c;
    memset(&c, 0, sizeof c);
    c.hdr.type = WFS_MSG_ACTUATE_CMD;
    c.hdr.version = WFS_IPC_VERSION;
    c.hdr.req_id = 0x01020304u;
    c.target_id = 7;
    c.kind = ACTUATE_KIND_DOOR;
    c.state = ACTUATE_DOOR_OPEN;
    unsigned char b[sizeof c];
    memcpy(b, &c, sizeof c);
    CHECK(b[0] == 0x42 && b[1] == 0x04);
    CHECK(b[2] == WFS_IPC_VERSION && b[3] == 0);
    CHECK(b[4] == 0x04 && b[7] == 0x01);
    CHECK(b[8] == 7 && b[12] == ACTUATE_KIND_DOOR && b[16] == ACTUATE_DOOR_OPEN);
    CHECK(b[20] == 0 && b[23] == 0);

    wfs_msg_actuate_state_t s;
    memset(&s, 0, sizeof s);
    s.hdr.type = WFS_MSG_ACTUATE_STATE;
    s.acts.n = 2;
    s.acts.a[0].target_id = 3;
    s.acts.a[0].kind = ACTUATE_KIND_DOOR;
    s.acts.a[1].target_id = 9;
    s.acts.a[1].kind = ACTUATE_KIND_POWER;
    s.acts.a[1].state = ACTUATE_POWER_ON;
    unsigned char sb[sizeof s];
    memcpy(sb, &s, sizeof s);
    CHECK(sb[8] == 2);                                  /* wfs_actuators_t.n          */
    CHECK(sb[16] == 3 && sb[20] == ACTUATE_KIND_DOOR);  /* first row                  */
    CHECK(sb[32] == 9 && sb[36] == ACTUATE_KIND_POWER && sb[40] == ACTUATE_POWER_ON);
}

/* The three errno values a reply may carry are all positive and different from each other. */
static void test_reply_errors(void) {
    CHECK(EINVAL > 0 && ENOENT > 0 && EBUSY > 0);
    CHECK(EINVAL != ENOENT && EINVAL != EBUSY && ENOENT != EBUSY);
}

int main(void) {
    test_codes();
    test_sizes_and_offsets();
    test_bytes();
    test_reply_errors();
    return UT_DONE();
}
