// SOURCES:
/* tests/contracts/c_errno_map.c -- constraint I-15, checklist B9: errmap.h returns the errno
 * that docs/filesystem-spec.md 8.1 names for each refusal.
 *
 * PROTECTED CONTRACT TEST (docs/testing.md section 3): add to it, never delete, skip or weaken
 * a line. The tables below are transcribed BY HAND from the spec, not generated from errmap.h,
 * so a wrong entry in the header cannot hide behind a copy of itself. Symbols are compared by
 * name through wfs_errno_name(): the host may lack some errno values or number them differently
 * from QNX, and the contract is about which symbol, not which number. */
#include <string.h>

#include "errmap.h"
#include "ut.h"

/* filesystem-spec 8.1, every row: the situation and the errno it MUST return. */
static const struct { const char *situation; int value; const char *symbol; } SPEC[] = {
    {"Path component does not exist (FS-90)",                         ENOENT,       "ENOENT"},
    {"Caller lacks a needed permission; or a deny rule matches (FS-91)", EACCES,    "EACCES"},
    {"Creating or copying matter; changing what may never change (FS-92)", EPERM,   "EPERM"},
    {"Hard link (FS-93)",                                             EMLINK,       "EMLINK"},
    {"Destination name exists (FS-94)",                               EEXIST,       "EEXIST"},
    {"Destination parent is not a place or container (FS-95)",        ENOTDIR,      "ENOTDIR"},
    {"Bad name; moving into itself; malformed control write (FS-96)", EINVAL,       "EINVAL"},
    {"Over payload (FS-97)",                                          EFBIG,        "EFBIG"},
    {"No free footprint; over load limit; does not fit; unstable (FS-98)", ENOSPC,  "ENOSPC"},
    {"No joint solution; not graspable (FS-99)",                      ERANGE,       "ERANGE"},
    {"No collision-free path (FS-100)",                               EHOSTUNREACH, "EHOSTUNREACH"},
    {"Carries objects that would fall; non-empty zone (FS-101)",      ENOTEMPTY,    "ENOTEMPTY"},
    {"Held, moving, locked; arming refused (FS-102)",                 EBUSY,        "EBUSY"},
    {"Not confirmed recently (FS-103)",                               ESTALE,       "ESTALE"},
    {"Grasp failed; slip; result not verified; internal failure (FS-104)", EIO,     "EIO"},
    {"Emergency stop during the operation; world stopped (FS-105)",   ECANCELED,    "ECANCELED"},
    {"World in observe; views; no bin (FS-106)",                      EROFS,        "EROFS"},
    {"Non-blocking caller would have to wait (FS-107)",               EAGAIN,       "EAGAIN"},
    {"Interrupted while waiting (FS-108)",                            EINTR,        "EINTR"},
};

#define N_SPEC ((int)(sizeof SPEC / sizeof SPEC[0]))

static int spec_value(const char *symbol) {
    for (int i = 0; i < N_SPEC; i++) {
        if (strcmp(SPEC[i].symbol, symbol) == 0) {
            return SPEC[i].value;
        }
    }
    return -1;
}

/* Each check of design-doc 11.2 against the spec row that covers its refusal. */
static const struct { wfs_check_e check; const char *symbol; } CHECKS[] = {
    {WFS_CHECK_MODE,         "EROFS"},         /* world in observe (FS-106)               */
    {WFS_CHECK_EXISTENCE,    "ENOENT"},        /* path component does not exist (FS-90)   */
    {WFS_CHECK_PERMISSION,   "EACCES"},        /* lacks a needed permission (FS-91)       */
    {WFS_CHECK_FRESHNESS,    "ESTALE"},        /* not confirmed recently (FS-103)         */
    {WFS_CHECK_AVAILABILITY, "EBUSY"},         /* held, moving, locked (FS-102)           */
    {WFS_CHECK_RULES,        "EACCES"},        /* a deny rule matches (FS-91)             */
    {WFS_CHECK_PAYLOAD,      "EFBIG"},         /* over payload (FS-97)                    */
    {WFS_CHECK_GRASPABLE,    "ERANGE"},        /* not graspable (FS-99)                   */
    {WFS_CHECK_CLEAR,        "ENOTEMPTY"},     /* carries objects that would fall (FS-101) */
    {WFS_CHECK_CAPACITY,     "ENOSPC"},        /* no free footprint (FS-98)               */
    {WFS_CHECK_LOAD,         "ENOSPC"},        /* over load limit (FS-98)                 */
    {WFS_CHECK_FIT,          "ENOSPC"},        /* does not fit (FS-98)                    */
    {WFS_CHECK_STABILITY,    "ENOSPC"},        /* unstable there (FS-98)                  */
    {WFS_CHECK_REACH,        "ERANGE"},        /* no joint solution (FS-99)               */
    {WFS_CHECK_PATH,         "EHOSTUNREACH"},  /* no collision-free path (FS-100)         */
};

static void test_spec_symbols_are_named(void) {
    /* Every errno the spec lists is one wfs_errno_name() can print, and no two rows share a
     * number (else one symbol would be printed for both). */
    for (int i = 0; i < N_SPEC; i++) {
        CHECK_STR_EQ(wfs_errno_name(SPEC[i].value), SPEC[i].symbol);
        for (int j = i + 1; j < N_SPEC; j++) {
            CHECK(SPEC[i].value != SPEC[j].value);
        }
    }
}

static void test_each_check_returns_its_row(void) {
    for (size_t i = 0; i < sizeof CHECKS / sizeof CHECKS[0]; i++) {
        CHECK_EQ_INT(wfs_check_errno(CHECKS[i].check), spec_value(CHECKS[i].symbol));
        CHECK_STR_EQ(wfs_errno_name(wfs_check_errno(CHECKS[i].check)), CHECKS[i].symbol);
    }
    CHECK_EQ_INT(wfs_check_errno(WFS_CHECK_NONE), 0);          /* approved: no errno */
}

static void test_the_two_second_errnos(void) {
    /* A stopped world returns ECANCELED instead of the mode check's EROFS (FS-105); a site
     * limit rule that is exceeded is "over load limit": ENOSPC (FS-98), not a deny's EACCES. */
    CHECK_EQ_INT(WFS_ERR_STOPPED, spec_value("ECANCELED"));
    CHECK_EQ_INT(WFS_ERR_RULE_LIMIT, spec_value("ENOSPC"));
}

int main(void) {
    test_spec_symbols_are_named();
    test_each_check_returns_its_row();
    test_the_two_second_errnos();
    return UT_DONE();
}
