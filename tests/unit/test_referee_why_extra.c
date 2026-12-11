// SOURCES: qnx/referee/why.c
/* tests/unit/test_referee_why_extra.c -- the sentences that had no row in content.md 4.2 and now
 * live in why.c (rows proposed in 4.2.1). Each is the wording its caller used before the move, so
 * these strings are the contract: if one changes here it changes on the user's screen. */
#include <string.h>

#include "../../qnx/referee/why.h"
#include "ut.h"

#define WHY_LEN 256

static void ends_clean(const char *s) {
    size_t n = strlen(s);
    CHECK(n >= 2);
    CHECK(s[n - 1] == '\n');
    CHECK(s[n - 2] == '.');
    for (size_t i = 0; i < n; i++) {
        CHECK((unsigned char)s[i] < 0x80);            /* content.md 13: ASCII only */
    }
}

int main(void) {
    char b[WHY_LEN];

    why_format_view_ro(b, sizeof b);
    CHECK_STR_EQ(b, "Views are read-only. The objects they list are moved by their own path.\n");
    ends_clean(b);
    why_format_bad_name(b, sizeof b);
    CHECK_STR_EQ(b, "The new name is not valid. Names are lower case letters, digits, '-', '_' and "
                    "'.', and do not start with a dot.\n");
    ends_clean(b);
    why_format_not_object(b, sizeof b);
    CHECK_STR_EQ(b, "Only objects can be renamed or moved.\n");
    why_format_exists(b, sizeof b, "orders/1042/gear");
    CHECK_STR_EQ(b, "orders/1042/gear is already there. Names are not overwritten.\n");
    why_format_into_self(b, sizeof b);
    CHECK_STR_EQ(b, "An object cannot be moved into itself.\n");

    why_format_judge_silent(b, sizeof b);
    CHECK_STR_EQ(b, "A service needed to judge the move did not answer.\n");
    why_format_plan_silent(b, sizeof b);
    CHECK_STR_EQ(b, "The planner did not answer.\n");
    why_format_ctrl_refused(b, sizeof b);
    CHECK_STR_EQ(b, "The controller did not accept the move.\n");
    why_format_simulate(b, sizeof b);
    CHECK_STR_EQ(b, "The mode is simulate. Nothing moves in simulate mode.\n");

    why_format_name_taken(b, sizeof b, "orders/1042", "gear");
    CHECK_STR_EQ(b, "orders/1042 already has something called gear.\n");
    why_format_name_invalid(b, sizeof b, ".hidden");
    CHECK_STR_EQ(b, ".hidden is not a name an object may have.\n");
    why_format_obstacles(b, sizeof b);
    CHECK_STR_EQ(b, "No path was planned: the scene has more obstacles than the planner can "
                    "hold.\n");
    why_format_plan_args(b, sizeof b, "gear");
    CHECK_STR_EQ(b, "The planner could not read the request to move gear. Try the move again.\n");
    why_format_plan_long(b, sizeof b, "gear", 40.0);
    CHECK_STR_EQ(b, "The motion for gear takes longer than the 40 s one plan can hold.\n");

    why_format_door_closed(b, sizeof b, "cabinet");
    CHECK_STR_EQ(b, "cabinet is closed. Open it first.\n");
    why_format_door_moving(b, sizeof b, "cabinet");
    CHECK_STR_EQ(b, "cabinet is moving. Try again in a moment.\n");
    why_format_switch_on(b, sizeof b, "bench/press");
    CHECK_STR_EQ(b, "bench/press is running. Switch it off first.\n");

    why_format_imagine_fall(b, sizeof b, "bolt", "shelf/top", 0.083);
    CHECK_STR_EQ(b, "bolt would fall off shelf/top. A simulated placement dropped it 83 mm.\n");
    why_format_imagine_tip(b, sizeof b, "bolt", "shelf/top", 12.4);
    CHECK_STR_EQ(b, "bolt would tip over on shelf/top. A simulated placement tilted it 12 "
                    "degrees.\n");
    why_format_imagine_slide(b, sizeof b, "bolt", "shelf/top", 0.031);
    CHECK_STR_EQ(b, "bolt would slide off its place on shelf/top. A simulated placement moved it "
                    "31 mm.\n");
    why_format_imagine_roll(b, sizeof b, "ball", "bench", 0.12);
    CHECK_STR_EQ(b, "ball would keep rolling on bench. It was still moving at 120 mm/s after a "
                    "simulated placement.\n");
    why_format_imagine_disturb(b, sizeof b, "bolt", "tote", "gear");
    CHECK_STR_EQ(b, "Placing bolt on tote would disturb gear in a simulated placement.\n");
    ends_clean(b);

    /* NULL buffer or no room: -1 for NULL, and a short buffer is cut, never overrun. */
    CHECK_EQ_INT(why_format_view_ro(NULL, 0), -1);
    CHECK_EQ_INT(why_format_exists(NULL, 10, "x"), -1);
    CHECK_EQ_INT(why_format_imagine_fall(NULL, 0, "a", "b", 0.1), -1);
    char small[8];
    memset(small, 'x', sizeof small);
    why_format_bad_name(small, sizeof small);
    CHECK(small[sizeof small - 1] == '\0');
    CHECK_EQ_INT(strlen(small), sizeof small - 1);
    CHECK_EQ_INT(why_format_door_closed(b, sizeof b, NULL), (int)strlen(" is closed. Open it first.\n"));

    /* A long path is cut to the length the sentence allows, not copied whole. */
    char path[400];
    memset(path, 'p', sizeof path - 1);
    path[sizeof path - 1] = '\0';
    char big[512];
    why_format_exists(big, sizeof big, path);
    CHECK_EQ_INT(strlen(big), 100 + strlen(" is already there. Names are not overwritten.\n"));
    return UT_DONE();
}
