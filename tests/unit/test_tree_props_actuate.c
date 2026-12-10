// SOURCES: qnx/tree/props_actuate.c qnx/tree/perm_logic.c
/* tests/unit/test_tree_props_actuate.c -- the ".door" and ".power" files: names and scopes,
 * the text a read returns, what a write may say, and who may write (mode, stop, w bit, a door
 * that is moving). `echo open > cabinet/.door` is the line the feature is named after. */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/props_actuate.h"
#include "errmap.h"
#include "ut.h"

static wfs_cred_t cred(uint32_t uid, uint32_t gid) {
    wfs_cred_t c;
    memset(&c, 0, sizeof c);
    c.uid = uid;
    c.gid = gid;
    return c;
}

static void test_names(void) {
    const props_actuate_info_t *d = props_actuate_find(".door", 5);
    const props_actuate_info_t *p = props_actuate_find(".power", 6);

    CHECK(d != NULL && d->id == PROP_ACT_DOOR && d->kind == ACTUATE_KIND_DOOR);
    CHECK(p != NULL && p->id == PROP_ACT_POWER && p->kind == ACTUATE_KIND_POWER);
    CHECK(props_actuate_find(".doo", 4) == NULL);          /* a prefix is not a match */
    CHECK(props_actuate_find(".doors", 6) == NULL);
    CHECK(props_actuate_find("door", 4) == NULL);          /* the dot is part of the name */
    CHECK(props_actuate_find(".DOOR", 5) == NULL);
    CHECK(props_actuate_find(NULL, 5) == NULL);
    CHECK(props_actuate_find(".door\0x", 7) == NULL);      /* the length counts every byte */
    CHECK(props_actuate_info(PROP_ACT_DOOR) == d);
    CHECK(props_actuate_info(PROP_ACT_POWER) == p);
    CHECK(props_actuate_info(PROP_ACT_NONE) == NULL);
    CHECK(props_actuate_info(PROP_ACT_COUNT) == NULL);
    /* a door is on a container place only; a switch is on a place or an object */
    CHECK_EQ_INT(d->scope, PROP_ACT_ON_PLACE);
    CHECK_EQ_INT(p->scope, PROP_ACT_ON_PLACE | PROP_ACT_ON_OBJECT);
}

static void test_format(void) {
    char buf[32];

    CHECK_EQ_INT(props_actuate_format(PROP_ACT_DOOR, ACTUATE_DOOR_CLOSED, buf, sizeof buf), 7);
    CHECK_STR_EQ(buf, "closed\n");
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_DOOR, ACTUATE_DOOR_OPEN, buf, sizeof buf), 5);
    CHECK_STR_EQ(buf, "open\n");
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_DOOR, ACTUATE_DOOR_MOVING, buf, sizeof buf), 7);
    CHECK_STR_EQ(buf, "moving\n");
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_POWER, ACTUATE_POWER_ON, buf, sizeof buf), 3);
    CHECK_STR_EQ(buf, "on\n");
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_POWER, ACTUATE_POWER_OFF, buf, sizeof buf), 4);
    CHECK_STR_EQ(buf, "off\n");

    /* a state the property does not have, an unknown id, no buffer, a buffer too small */
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_POWER, 2, buf, sizeof buf), -1);
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_DOOR, 3, buf, sizeof buf), -1);
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_NONE, 0, buf, sizeof buf), -1);
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_DOOR, 0, NULL, 8), -1);
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_DOOR, 0, buf, 0), -1);
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_DOOR, ACTUATE_DOOR_CLOSED, buf, 7), -1);
    CHECK_EQ_INT(props_actuate_format(PROP_ACT_DOOR, ACTUATE_DOOR_CLOSED, buf, 8), 7);
}

/* What `echo` and `printf` send, and what is not a command. */
static void test_parse(void) {
    uint32_t s = 99;

    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "open\n", 5, &s), 0);
    CHECK_EQ_INT(s, ACTUATE_DOOR_OPEN);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "open", 4, &s), 0);        /* printf */
    CHECK_EQ_INT(s, ACTUATE_DOOR_OPEN);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "closed\n", 7, &s), 0);
    CHECK_EQ_INT(s, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "on\n", 3, &s), 0);
    CHECK_EQ_INT(s, ACTUATE_POWER_ON);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "off", 3, &s), 0);
    CHECK_EQ_INT(s, ACTUATE_POWER_OFF);

    /* round trip: every state a client can set reads back as the word it wrote */
    for (uint32_t st = 0; st <= ACTUATE_DOOR_OPEN; st++) {
        char buf[16];
        uint32_t back = 99;
        CHECK(props_actuate_format(PROP_ACT_DOOR, st, buf, sizeof buf) > 0);
        CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, buf, strlen(buf), &back), 0);
        CHECK_EQ_INT(back, st);
        CHECK(props_actuate_format(PROP_ACT_POWER, st, buf, sizeof buf) > 0);
        CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, buf, strlen(buf), &back), 0);
        CHECK_EQ_INT(back, st);
    }

    /* refused: *state is left alone */
    s = 7;
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "moving\n", 7, &s), EINVAL);  /* read only */
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "close\n", 6, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "OPEN\n", 5, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "open \n", 6, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, " open\n", 6, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "open\r\n", 6, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "open\n\n", 6, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "open\nclosed\n", 12, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "open\0", 5, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, "on\n", 3, &s), EINVAL);      /* wrong word */
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "open\n", 5, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "1\n", 2, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "true\n", 5, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "o\n", 2, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "", 0, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "\n", 1, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_NONE, "on\n", 3, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_COUNT, "on\n", 3, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, NULL, 3, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_POWER, "on\n", 3, NULL), EINVAL);
    CHECK_EQ_INT(s, 7);

    /* a long write is refused before it is read (FS-73: 255 bytes at most) */
    char big[400];
    memset(big, 'a', sizeof big);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, big, 256, &s), EINVAL);
    CHECK_EQ_INT(props_actuate_parse(PROP_ACT_DOOR, big, sizeof big, &s), EINVAL);
    CHECK_EQ_INT(s, 7);
}

static void test_write_permission(void) {
    perm_owner_t node = { 1001, 101, 0664 };            /* owner and group may write */
    props_actuate_world_t act = { 1, 0 };
    wfs_cred_t owner = cred(1001, 101);
    wfs_cred_t group = cred(1002, 101);
    wfs_cred_t other = cred(2000, 200);
    wfs_cred_t root = cred(0, 0);
    const char *why = "unset";

    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, &act,
                                           ACTUATE_DOOR_CLOSED, &why), 0);
    CHECK(why == NULL);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_POWER, &group, &node, &act, 0, &why), 0);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_POWER, &other, &node, &act, 0, &why), EACCES);
    CHECK(why == NULL);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &root, &node, &act, 0, &why), 0);
    node.mode = 0000;                                   /* nobody holds w, root still passes */
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, &act, 0, &why), EACCES);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &root, &node, &act, 0, &why), 0);
    node.mode = 0664;
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, &act, 0, NULL), 0);
}

/* Mode first, then the permission: an observer is told the mode, whoever it is. */
static void test_write_mode_and_stop(void) {
    perm_owner_t node = { 1001, 101, 0664 };
    props_actuate_world_t observe = { 0, 0 };           /* a zeroed world is observe */
    props_actuate_world_t stopped = { 1, 1 };
    props_actuate_world_t stopped_obs = { 0, 1 };
    wfs_cred_t owner = cred(1001, 101);
    wfs_cred_t other = cred(2000, 200);
    const char *why = NULL;

    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, &observe, 0, &why), EROFS);
    CHECK(why != NULL && strcmp(why, "The mode is observe. Nothing moves in observe mode.\n") == 0);
    why = "unset";
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &other, &node, &observe, 0, &why), EROFS);
    CHECK(why != NULL && strcmp(why, PROPS_ACT_WHY_OBSERVE) == 0);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_POWER, &owner, &node, &observe, 0, NULL), EROFS);

    why = "unset";
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, &stopped, 0, &why),
                 ECANCELED);
    CHECK(why == NULL);                                 /* the caller adds the time */
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &other, &node, &stopped, 0, &why),
                 ECANCELED);
    /* the stop outranks the mode */
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, &stopped_obs, 0, &why),
                 ECANCELED);
    CHECK(PROPS_ACT_WHY_OBSERVE[strlen(PROPS_ACT_WHY_OBSERVE) - 1] == '\n');
}

static void test_write_door_moving(void) {
    perm_owner_t node = { 1001, 101, 0664 };
    props_actuate_world_t act = { 1, 0 };
    wfs_cred_t owner = cred(1001, 101);
    wfs_cred_t other = cred(2000, 200);

    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, &act,
                                           ACTUATE_DOOR_MOVING, NULL), EBUSY);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, &act,
                                           ACTUATE_DOOR_OPEN, NULL), 0);
    /* the permission is told before the door: a stranger gets EACCES, not EBUSY */
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &other, &node, &act,
                                           ACTUATE_DOOR_MOVING, NULL), EACCES);
    /* a switch has no moving state: the same number means "on" and is no obstacle */
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_POWER, &owner, &node, &act,
                                           ACTUATE_DOOR_MOVING, NULL), 0);
}

static void test_write_bad_arguments(void) {
    perm_owner_t node = { 1001, 101, 0664 };
    props_actuate_world_t act = { 1, 0 };
    wfs_cred_t owner = cred(1001, 101);
    const char *why = "unset";

    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_NONE, &owner, &node, &act, 0, &why), EINVAL);
    CHECK(why == NULL);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_COUNT, &owner, &node, &act, 0, NULL), EINVAL);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, NULL, &node, &act, 0, NULL), EINVAL);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, NULL, &act, 0, NULL), EINVAL);
    CHECK_EQ_INT(props_actuate_check_write(PROP_ACT_DOOR, &owner, &node, NULL, 0, NULL), EINVAL);
}

int main(void) {
    test_names();
    test_format();
    test_parse();
    test_write_permission();
    test_write_mode_and_stop();
    test_write_door_moving();
    test_write_bad_arguments();
    return UT_DONE();
}
