// SOURCES: qnx/whatif/past.c
/* /past time words (P1-3): the forms past_parse_time reads, the names past_format_name writes,
 * and the round trip between them. Times are checked against epoch values worked out with
 * Python's calendar.timegm, not with this code. */
#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/whatif/past.h"

#define IST 19800                      /* +05:30 */
#define T0  1797223951LL               /* 2026-12-14 04:52:31 UTC = 10:22:31 IST */
#define IST_MIDNIGHT 1797186600LL      /* 2026-12-14 00:00:00 IST */

static void test_format(void) {
    char n[WFS_PAST_NAME_LEN];
    CHECK_EQ_INT(past_format_name(T0, IST, n, sizeof n), 15);
    CHECK_STR_EQ(n, "20261214-102231");
    CHECK_EQ_INT(past_format_name(T0, 0, n, sizeof n), 15);
    CHECK_STR_EQ(n, "20261214-045231");
    CHECK_EQ_INT(past_format_name(T0, -18000, n, sizeof n), 15);      /* the day before, west */
    CHECK_STR_EQ(n, "20261213-235231");
    CHECK_EQ_INT(past_format_name(0, 0, n, sizeof n), 15);
    CHECK_STR_EQ(n, "19700101-000000");
    CHECK_EQ_INT(past_format_name(1709251199LL, 0, n, sizeof n), 15);  /* 2024-02-29 leap day */
    CHECK_STR_EQ(n, "20240229-235959");
    CHECK_EQ_INT(past_format_name(951868800LL, 0, n, sizeof n), 15);   /* 2000-03-01 */
    CHECK_STR_EQ(n, "20000301-000000");
    CHECK_EQ_INT(past_format_name(T0, 0, n, 15), -1);                 /* no room for the NUL */
    CHECK_EQ_INT(past_format_name(T0, 0, NULL, 16), -1);
}

static int64_t parse_ok(const char *w, int64_t now) {
    int64_t t = -1;
    int rc = past_parse_time(w, now, IST, &t);
    CHECK_EQ_INT(rc, 0);
    return t;
}

static void bad(const char *w, int64_t now) {
    int64_t t = 777;
    CHECK_EQ_INT(past_parse_time(w, now, IST, &t), EINVAL);
    CHECK_EQ_INT(t, 777);                         /* an error leaves the answer alone */
}

static void test_parse(void) {
    const int64_t now = T0 + 3600;                 /* 11:22:31 IST */
    CHECK_EQ_INT(parse_ok("now", now), now);
    CHECK_EQ_INT(parse_ok("-90s", now), now - 90);
    CHECK_EQ_INT(parse_ok("-5m", now), now - 300);
    CHECK_EQ_INT(parse_ok("-2h", now), now - 7200);
    CHECK_EQ_INT(parse_ok("-1d", now), now - 86400);
    CHECK_EQ_INT(parse_ok("-0s", now), now);
    CHECK_EQ_INT(parse_ok("10:00", now), IST_MIDNIGHT + 36000);
    CHECK_EQ_INT(parse_ok("10:00:30", now), IST_MIDNIGHT + 36030);
    CHECK_EQ_INT(parse_ok("9:05", now), IST_MIDNIGHT + 32700);
    CHECK_EQ_INT(parse_ok("09:05", now), IST_MIDNIGHT + 32700);
    CHECK_EQ_INT(parse_ok("1000", now), IST_MIDNIGHT + 36000);
    CHECK_EQ_INT(parse_ok("100030", now), IST_MIDNIGHT + 36030);
    CHECK_EQ_INT(parse_ok("00:00", now), IST_MIDNIGHT);
    CHECK_EQ_INT(parse_ok("20261214-102231", now), T0);
    CHECK_EQ_INT(parse_ok("20240229-235959", now), 1709251199LL - IST);   /* a leap day */
    /* the same word in another zone is another instant: 04:00 UTC, not 04:00 IST */
    int64_t u = -1;
    CHECK_EQ_INT(past_parse_time("04:00", now, 0, &u), 0);
    CHECK_EQ_INT(u, 1797206400LL + 4 * 3600);   /* midnight UTC of 2026-12-14, plus 04:00 */
}

static void test_refusals(void) {
    const int64_t now = T0 + 3600;
    bad("", now);
    bad("abc", now);
    bad("25:00", now);
    bad("10:60", now);
    bad("10:5", now);
    bad("10:00:60", now);
    bad("1060", now);
    bad("12345", now);                              /* five digits are no time */
    bad("-", now);
    bad("-m", now);
    bad("-5x", now);
    bad("-5", now);
    bad("--5m", now);
    bad("20261314-102231", now);                    /* month 13 */
    bad("20260230-000000", now);                    /* 30 February */
    bad("20230229-120000", now);                    /* 2023 is not a leap year */
    bad("20261214 102231", now);
    bad("20261214-1022310", now);
    bad("15:00", now);                              /* later than now: not today's */
    bad("20261214-235959", now);                    /* the future, whole date */
    bad("1234567890123456789012345", now);          /* longer than any time word */
    int64_t t;
    CHECK_EQ_INT(past_parse_time(NULL, now, IST, &t), EINVAL);
    CHECK_EQ_INT(past_parse_time("now", now, IST, NULL), EINVAL);
}

static void test_round_trip(void) {
    const int64_t now = T0 + 90000;
    for (int64_t t = T0 - 200000; t <= T0 + 80000; t += 7919) {
        char n[WFS_PAST_NAME_LEN];
        int64_t back = -1;
        CHECK_EQ_INT(past_format_name(t, IST, n, sizeof n), 15);
        CHECK_EQ_INT(past_parse_time(n, now, IST, &back), 0);
        CHECK_EQ_INT(back, t);
    }
}

int main(void) {
    test_format();
    test_parse();
    test_refusals();
    test_round_trip();
    return UT_DONE();
}
