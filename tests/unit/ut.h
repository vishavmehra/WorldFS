/* tests/unit/ut.h -- tiny test harness (docs/testing.md 2.1). No framework.
 * End main() with: return UT_DONE();   (0 if every check passed, else 1)
 * Counters live in a static inline function so unused macros never trigger a warning. */
#ifndef WFS_UT_H
#define WFS_UT_H

#include <stdio.h>
#include <string.h>
#include <math.h>

static inline int *ut_n(void) { static int n[2]; return n; }   /* [0] checks, [1] failed */
#define UT_CHECKS (ut_n()[0])
#define UT_FAILED (ut_n()[1])
#define UT_FAIL_HEAD() (UT_FAILED++, fprintf(stderr, "%s:%d: CHECK failed: ", __FILE__, __LINE__))

#define CHECK(cond) do { UT_CHECKS++; \
    if (!(cond)) { UT_FAIL_HEAD(); fprintf(stderr, "%s\n", #cond); } } while (0)

#define CHECK_NEAR(a, b, tol) do { double ut_a = (a), ut_b = (b), ut_t = (tol); UT_CHECKS++; \
    if (!(fabs(ut_a - ut_b) <= ut_t)) { UT_FAIL_HEAD(); \
        fprintf(stderr, "%s ~ %s: %.17g vs %.17g (tol %g)\n", #a, #b, ut_a, ut_b, ut_t); } \
    } while (0)

#define CHECK_EQ_INT(a, b) do { long long ut_a = (a), ut_b = (b); UT_CHECKS++; \
    if (ut_a != ut_b) { UT_FAIL_HEAD(); \
        fprintf(stderr, "%s == %s: %lld vs %lld\n", #a, #b, ut_a, ut_b); } } while (0)

#define CHECK_STR_EQ(a, b) do { const char *ut_a = (a), *ut_b = (b); UT_CHECKS++; \
    if (strcmp(ut_a, ut_b) != 0) { UT_FAIL_HEAD(); \
        fprintf(stderr, "%s == %s: \"%s\" vs \"%s\"\n", #a, #b, ut_a, ut_b); } } while (0)

#define UT_DONE() (printf("%s: %d checks, %d failed\n", __FILE__, UT_CHECKS, UT_FAILED), \
                   UT_FAILED ? 1 : 0)

#endif /* WFS_UT_H */
