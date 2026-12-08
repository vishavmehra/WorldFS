// SOURCES:
/* tests/unit/test_referee_errmap.c -- check ids, names and errno per check (spec 8.1).
 * Compares symbolic names, never raw numbers: the host may lack some errno values. */
#include "errmap.h"
#include "ut.h"

static void test_order_and_names(void) {
    /* Processing order of constraints 3.1: mode, existence, [permission], freshness,
     * availability, rules, payload, graspable, clear, capacity, load, fit, stability, then
     * the planner's reach and path. The enum value is the check number of design-doc 11.2. */
    CHECK_EQ_INT(WFS_CHECK_MODE, 1);
    CHECK_EQ_INT(WFS_CHECK_EXISTENCE, 2);
    CHECK_EQ_INT(WFS_CHECK_PERMISSION, 3);
    CHECK_EQ_INT(WFS_CHECK_FRESHNESS, 4);
    CHECK_EQ_INT(WFS_CHECK_AVAILABILITY, 5);
    CHECK_EQ_INT(WFS_CHECK_RULES, 6);
    CHECK_EQ_INT(WFS_CHECK_PAYLOAD, 7);
    CHECK_EQ_INT(WFS_CHECK_GRASPABLE, 8);
    CHECK_EQ_INT(WFS_CHECK_CLEAR, 9);
    CHECK_EQ_INT(WFS_CHECK_CAPACITY, 10);
    CHECK_EQ_INT(WFS_CHECK_LOAD, 11);
    CHECK_EQ_INT(WFS_CHECK_FIT, 12);
    CHECK_EQ_INT(WFS_CHECK_STABILITY, 13);
    CHECK_EQ_INT(WFS_CHECK_REACH, 14);
    CHECK_EQ_INT(WFS_CHECK_PATH, 15);
    CHECK_STR_EQ(wfs_check_name(WFS_CHECK_MODE), "mode");
    CHECK_STR_EQ(wfs_check_name(WFS_CHECK_CLEAR), "clear");
    CHECK_STR_EQ(wfs_check_name(WFS_CHECK_PATH), "path");
    CHECK_STR_EQ(wfs_check_name((wfs_check_e)99), "none");
}

static void test_errno_per_check(void) {
    static const struct { wfs_check_e c; const char *name; } want[] = {
        {WFS_CHECK_MODE, "EROFS"},         {WFS_CHECK_EXISTENCE, "ENOENT"},
        {WFS_CHECK_PERMISSION, "EACCES"},  {WFS_CHECK_FRESHNESS, "ESTALE"},
        {WFS_CHECK_AVAILABILITY, "EBUSY"}, {WFS_CHECK_RULES, "EACCES"},
        {WFS_CHECK_PAYLOAD, "EFBIG"},      {WFS_CHECK_GRASPABLE, "ERANGE"},
        {WFS_CHECK_CLEAR, "ENOTEMPTY"},    {WFS_CHECK_CAPACITY, "ENOSPC"},
        {WFS_CHECK_LOAD, "ENOSPC"},        {WFS_CHECK_FIT, "ENOSPC"},
        {WFS_CHECK_STABILITY, "ENOSPC"},   {WFS_CHECK_REACH, "ERANGE"},
        {WFS_CHECK_PATH, "EHOSTUNREACH"}};
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        CHECK_STR_EQ(wfs_errno_name(wfs_check_errno(want[i].c)), want[i].name);
    }
    CHECK_STR_EQ(wfs_errno_name(WFS_ERR_STOPPED), "ECANCELED");
    CHECK_STR_EQ(wfs_errno_name(WFS_ERR_RULE_LIMIT), "ENOSPC");
    CHECK_EQ_INT(wfs_check_errno(WFS_CHECK_NONE), 0);
    CHECK_STR_EQ(wfs_errno_name(0), "OK");
    CHECK_STR_EQ(wfs_errno_name(-12345), "EUNKNOWN");
}

static void test_names_unique(void) {
    /* The name table is a linear search: two names on one value would hide one of them. */
    static const int errs[] = {EPERM, ENOENT, EIO, EACCES, EBUSY, EEXIST, ENOTDIR, EINVAL,
        EFBIG, ENOSPC, EROFS, EMLINK, ERANGE, ENOTEMPTY, EHOSTUNREACH, ESTALE, ECANCELED,
        EAGAIN, EINTR};
    int n = (int)(sizeof errs / sizeof errs[0]);
    for (int i = 0; i < n; i++) {
        CHECK(strcmp(wfs_errno_name(errs[i]), "EUNKNOWN") != 0);
        for (int j = i + 1; j < n; j++) {
            CHECK(errs[i] != errs[j]);
        }
    }
}

int main(void) {
    test_order_and_names();
    test_errno_per_check();
    test_names_unique();
    return UT_DONE();
}
