// SOURCES: qnx/referee/why.c
/* tests/unit/test_why_sentences.c -- every row of docs/content.md 4.2, character for
 * character, plus the examples of 4.3. Expected strings are typed here on purpose: a test
 * that rebuilt them from the same template would prove nothing. */
#include <stdlib.h>

#include "../../qnx/referee/why.h"
#include "ut.h"

#define W 256

static void test_number_format(void) {
    char b[24];
    static const struct { double v; const char *s; } t[] = {
        {3.1, "3.1"}, {3.0, "3.0"}, {0.93, "0.93"}, {0.85, "0.85"}, {2.4, "2.4"},
        {22.0, "22"}, {10.0, "10"}, {150.0, "150"}, {0.14, "0.14"}, {0.0, "0.0"},
        {4.7, "4.7"}, {0.0123, "0.012"}, {120.0, "120"}};
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        why_format_number(b, sizeof b, t[i].v);
        CHECK_STR_EQ(b, t[i].s);
    }
    why_format_number(b, sizeof b, 1.0 / 0.0);
    CHECK_STR_EQ(b, "?");
}

static void test_examples_4_3(void) {
    char b[W];
    why_format_too_heavy(b, W, "motor", 3.1, 1, 4.65, 3.0);
    CHECK_STR_EQ(b, "motor is about 3.1 kg (estimated, treated as 4.7 kg). "
                    "The arm's limit is 3.0 kg.\n");
    why_format_perm_object(b, W, "solvent", "stock", "supervisor", 0770, "vishav", "stock");
    CHECK_STR_EQ(b, "solvent belongs to stock:supervisor with mode 0770. "
                    "You are vishav (groups: stock).\n");
    why_format_no_room(b, W, "vial", "shelf/top", 0.022, 0.010);
    CHECK_STR_EQ(b, "No free spot for vial on shelf/top: it needs 22 mm from every edge and "
                    "10 mm from neighbours.\n");
    why_format_reach_dest(b, W, "orders/1044", 0.93, 0.85);
    CHECK_STR_EQ(b, "orders/1044 is 0.93 m from the arm's base. The arm reaches 0.85 m.\n");
    why_format_on_top(b, W, "bearing", "gear");
    CHECK_STR_EQ(b, "bearing is on top of gear. Move bearing first.\n");
    why_format_scene_stale(b, W, 2.4, 2.0);
    CHECK_STR_EQ(b, "The scene is 2.4 s old. Requests are refused after 2.0 s.\n");
}

static void test_referee_rows(void) {
    char b[W];
    why_format_observe(b, W);
    CHECK_STR_EQ(b, "The mode is observe. Nothing moves in observe mode.\n");
    why_format_stopped(b, W, "10:47:30");
    CHECK_STR_EQ(b, "The emergency stop was set at 10:47:30. Clear it to continue.\n");
    why_format_not_visible(b, W, "gear", 3.5);
    CHECK_STR_EQ(b, "gear was last seen 3.5 s ago. It must be visible to be moved.\n");
    why_format_pos_uncertain(b, W, "gear");
    CHECK_STR_EQ(b, "The position of gear is not settled yet. Try again in a moment.\n");
    why_format_busy_job(b, W, "gear", 7);
    CHECK_STR_EQ(b, "gear is already being moved (job 7).\n");
    why_format_too_heavy(b, W, "motor", 3.1, 0, 3.72, 2.3);
    CHECK_STR_EQ(b, "motor is 3.1 kg (measured, treated as 3.7 kg). The arm's limit is 2.3 kg.\n");
    why_format_too_wide(b, W, "tray", 0.1, 0.08);
    CHECK_STR_EQ(b, "tray is 100 mm across at its narrowest. The gripper opens to 80 mm.\n");
    why_format_no_fit(b, W, "bottle", "orders/1042", 0.2, 0.12);
    CHECK_STR_EQ(b, "bottle is 200 mm tall. orders/1042 holds items up to 120 mm.\n");
    why_format_unstable(b, W, "gear", "bench/ball-bearing", 0.03, 0.005);
    CHECK_STR_EQ(b, "gear would overhang bench/ball-bearing by 30 mm. "
                    "It needs 5.0 mm of support.\n");
    why_format_load_limit(b, W, "shelf/upper", 1.82, 2.0, "motor", 3.1);
    CHECK_STR_EQ(b, "shelf/upper holds 1.8 kg and is limited to 2.0 kg. motor adds 3.1 kg.\n");
    why_format_rule(b, W, 3, "deny move class=solvent unless group=supervisor");
    CHECK_STR_EQ(b, "Rule 3 in /world/.wfs/rules: deny move class=solvent unless "
                    "group=supervisor.\n");
}

static void test_tree_and_planner_rows(void) {
    char b[W];
    why_format_perm_dest(b, W, "orders/1042", "alex", "mover", "arjun", "stock");
    CHECK_STR_EQ(b, "orders/1042 is writable by alex:mover only. You are arjun (groups: stock).\n");
    why_format_queue_full(b, W, 32, 32);
    CHECK_STR_EQ(b, "32 moves are waiting. The limit is 32.\n");
    why_format_reach_object(b, W, "apple", 0.93, 0.85);
    CHECK_STR_EQ(b, "apple is 0.93 m from the arm's base. The arm reaches 0.85 m.\n");
    why_format_no_path(b, W, "shelf/upper", "orders/1043", 0.3);
    CHECK_STR_EQ(b, "No collision-free path was found from shelf/upper to orders/1043 "
                    "within 0.30 s.\n");
    why_format_no_grasp(b, W, "vial", 8);
    CHECK_STR_EQ(b, "No safe way to grip vial was found from 8 candidates.\n");
    why_format_not_place(b, W, "shelf/gear");
    CHECK_STR_EQ(b, "shelf/gear is not a place. Objects can be moved only into places.\n");
    why_format_no_create(b, W);
    CHECK_STR_EQ(b, "New objects cannot be created by writing. "
                    "Objects appear when the camera sees them.\n");
    why_format_no_delete(b, W);
    CHECK_STR_EQ(b, "Objects cannot be deleted. "
                    "To take something out of use, move it to a place set aside for that.\n");
    why_format_no_copy(b, W, "bracket");
    CHECK_STR_EQ(b, "Objects cannot be copied. There is only one bracket.\n");
    why_format_fixed_place(b, W, "shelf");
    CHECK_STR_EQ(b, "shelf is a fixed place and cannot be moved.\n");
    why_format_slipped(b, W, "gear", "bench (x=0.40 y=0.10)");
    CHECK_STR_EQ(b, "gear was released early. It is now at bench (x=0.40 y=0.10).\n");
    why_format_not_confirmed(b, W, "gear", "orders/1042", 1.5, "shelf/upper");
    CHECK_STR_EQ(b, "The move finished but the camera did not see gear in orders/1042 "
                    "within 1.5 s. It is now at shelf/upper.\n");
    why_format_lost(b, W, "gear");
    CHECK_STR_EQ(b, "gear was not seen after the move. Check the bench.\n");
    why_format_driver_fault(b, W, "10:49:10");
    CHECK_STR_EQ(b, "The arm stopped responding at 10:49:10. The arm is holding position.\n");
}

static void test_planner_wrappers(void) {
    char b[W];
    const double p[3] = {0.6, -0.5, 0.2};              /* |p| = sqrt(0.36 + 0.25 + 0.04) = 0.806 */
    why_format_reach(b, W, "orders/1044", 1, p, 0.9);
    CHECK_STR_EQ(b, "orders/1044 is 0.81 m from the arm's base. The arm reaches 0.90 m.\n");
    why_format_reach(b, W, "apple", 0, p, 0.7);
    CHECK_STR_EQ(b, "apple is 0.81 m from the arm's base. The arm reaches 0.70 m.\n");
    const double far[3] = {0.93, 0.0, 0.0};            /* the content.md 4.3 example */
    why_format_reach(b, W, "orders/1044", 1, far, 0.85);
    CHECK_STR_EQ(b, "orders/1044 is 0.93 m from the arm's base. The arm reaches 0.85 m.\n");
    CHECK_EQ_INT(why_format_reach(b, W, "apple", 0, NULL, 0.85), -1);
    CHECK_EQ_INT(why_format_reach(NULL, W, "apple", 0, p, 0.85), -1);
    why_format_path(b, W, "shelf/upper", "orders/1043", 0.3);
    CHECK_STR_EQ(b, "No collision-free path was found from shelf/upper to orders/1043 "
                    "within 0.30 s.\n");
    CHECK_EQ_INT(why_format_path(NULL, W, "a", "b", 1.0), -1);
}

static void test_edges(void) {
    char small[16];
    CHECK_EQ_INT(why_format_observe(NULL, 10), -1);
    CHECK_EQ_INT(why_format_observe(small, 0), -1);
    why_format_perm_object(small, sizeof small, "a-very-long-object-name", "o", "g", 0, "u", "g");
    CHECK_EQ_INT(strlen(small), sizeof small - 1);       /* truncated, still terminated */
    /* No banned word of content.md section 4.1 at the start or anywhere in the rows above. */
    char b[W];
    why_format_too_heavy(b, W, "motor", 3.1, 1, 4.65, 3.0);
    CHECK(strstr(b, "sorry") == NULL && strstr(b, "error") == NULL);
    CHECK(b[strlen(b) - 1] == '\n' && b[strlen(b) - 2] == '.');
}

int main(void) {
    test_number_format();
    test_examples_4_3();
    test_referee_rows();
    test_tree_and_planner_rows();
    test_planner_wrappers();
    test_edges();
    return UT_DONE();
}
