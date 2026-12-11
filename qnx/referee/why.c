/* qnx/referee/why.c -- refusal sentences. The templates are copied from docs/content.md 4.2;
 * change a word there first, then here. Pure: no QNX call, no allocation. */
#include "why.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct { char s[24]; } num_t;

void why_format_number(char *buf, size_t len, double v) {
    if (buf == NULL || len == 0) {
        return;
    }
    if (!isfinite(v)) {
        snprintf(buf, len, "?");
        return;
    }
    double a = fabs(v);
    /* Two significant figures: 3.1, 0.85, 22, 150. Never fewer than 0 decimals. */
    int dec = (a == 0.0) ? 1 : 1 - (int)floor(log10(a));
    if (dec < 0) {
        dec = 0;
    }
    if (dec > 6) {
        dec = 6;
    }
    snprintf(buf, len, "%.*f", dec, v);
}

static num_t num(double v) {
    num_t n;
    why_format_number(n.s, sizeof n.s, v);
    return n;
}

static num_t num_mm(double metres) { return num(metres * 1000.0); }

#define OUT(...) (buf == NULL || len == 0 ? -1 : snprintf(buf, len, __VA_ARGS__))

int why_format_observe(char *buf, size_t len) {
    return OUT("The mode is observe. Nothing moves in observe mode.\n");
}

int why_format_stopped(char *buf, size_t len, const char *time_hms) {
    return OUT("The emergency stop was set at %s. Clear it to continue.\n", time_hms);
}

int why_format_scene_stale(char *buf, size_t len, double age_s, double limit_s) {
    return OUT("The scene is %s s old. Requests are refused after %s s.\n",
               num(age_s).s, num(limit_s).s);
}

int why_format_not_visible(char *buf, size_t len, const char *obj, double age_s) {
    return OUT("%s was last seen %s s ago. It must be visible to be moved.\n",
               obj, num(age_s).s);
}

/* Also the ESTALE sentence for a number the referee cannot read (inputs.c). "Try again" is only
   true if the next scene is clean, so the tracker must never publish a non-finite value. */
int why_format_pos_uncertain(char *buf, size_t len, const char *obj) {
    return OUT("The position of %s is not settled yet. Try again in a moment.\n", obj);
}

int why_format_busy_job(char *buf, size_t len, const char *obj, unsigned job_id) {
    return OUT("%s is already being moved (job %u).\n", obj, job_id);
}

int why_format_locked(char *buf, size_t len, const char *obj, unsigned pid) {
    /* PLACEHOLDER sentence, see why.h. */
    return OUT("%s is reserved by process %u.\n", obj, pid);
}

int why_format_missing(char *buf, size_t len, const char *kind, unsigned id) {
    /* PLACEHOLDER sentence, see why.h. */
    return OUT("No %s with id %u is in the scene.\n", kind, id);
}

int why_format_fragile_support(char *buf, size_t len, const char *place) {
    /* PLACEHOLDER sentence, see why.h. */
    return OUT("%s is fragile. Nothing can be stacked on it.\n", place);
}

int why_format_height_unknown(char *buf, size_t len, const char *name, why_hu_action_e action) {
    /* PLACEHOLDER sentence, see why.h. */
    static const char *const what[] = {"stacking onto it", "placing anything in it",
                                       "fitting it into a container", "standing it on a surface"};
    return OUT("%s was seen by a camera without depth, so its height is unknown; %s is refused "
               "to be safe.\n", name, what[(unsigned)action < 4 ? action : 0]);
}

int why_format_too_heavy(char *buf, size_t len, const char *obj, double mass_kg, int estimated,
                         double treated_kg, double limit_kg) {
    /* "about" belongs to estimated values only (content.md 4.1); a measured mass is exact. */
    return OUT("%s is %s%s kg (%s, treated as %s kg). The arm's limit is %s kg.\n",
               obj, estimated ? "about " : "", num(mass_kg).s, estimated ? "estimated" : "measured",
               num(treated_kg).s, num(limit_kg).s);
}

int why_format_fragile_heavy(char *buf, size_t len, const char *obj, double mass_kg,
                             double limit_kg) {
    return OUT("%s is fragile and weighs about %s g; the gentle grip carries fragile parts only up "
               "to %s g.\n", obj, num(mass_kg * 1000.0).s, num(limit_kg * 1000.0).s);
}

int why_format_too_wide(char *buf, size_t len, const char *obj, double width_m, double max_m) {
    return OUT("%s is %s mm across at its narrowest. The gripper opens to %s mm.\n",
               obj, num_mm(width_m).s, num_mm(max_m).s);
}

int why_format_on_top(char *buf, size_t len, const char *other, const char *obj) {
    return OUT("%s is on top of %s. Move %s first.\n", other, obj, other);
}

int why_format_no_room(char *buf, size_t len, const char *obj, const char *place,
                       double margin_m, double clear_m) {
    return OUT("No free spot for %s on %s: it needs %s mm from every edge and %s mm from "
               "neighbours.\n", obj, place, num_mm(margin_m).s, num_mm(clear_m).s);
}

int why_format_no_fit(char *buf, size_t len, const char *obj, const char *place,
                      double height_m, double max_m) {
    return OUT("%s is %s mm tall. %s holds items up to %s mm.\n",
               obj, num_mm(height_m).s, place, num_mm(max_m).s);
}

int why_format_unstable(char *buf, size_t len, const char *obj, const char *place,
                        double over_m, double margin_m) {
    return OUT("%s would overhang %s by %s mm. It needs %s mm of support.\n",
               obj, place, num_mm(over_m).s, num_mm(margin_m).s);
}

int why_format_load_limit(char *buf, size_t len, const char *place, double now_kg,
                          double limit_kg, const char *obj, double adds_kg) {
    return OUT("%s holds %s kg and is limited to %s kg. %s adds %s kg.\n",
               place, num(now_kg).s, num(limit_kg).s, obj, num(adds_kg).s);
}

/* "<head><text><tail>", where only text may be cut (with "...") when buf is short, so the
 * sentence always ends the way a sentence must (content.md 4.1). A rule line can be 255 long. */
static int out_cut(char *buf, size_t len, const char *head, const char *text, const char *tail) {
    if (buf == NULL || len == 0) {
        return -1;
    }
    size_t hl = strlen(head), tl = strlen(tail), xl = strlen(text);
    if (hl + xl + tl < len) {
        return snprintf(buf, len, "%s%s%s", head, text, tail);
    }
    size_t room = (len > hl + tl + 4) ? len - hl - tl - 4 : 0;
    return snprintf(buf, len, "%s%.*s...%s", head, (int)room, text, tail);
}

int why_format_rule(char *buf, size_t len, unsigned line, const char *rule_text) {
    char head[48];
    snprintf(head, sizeof head, "Rule %u in /world/.wfs/rules: ", line);
    return out_cut(buf, len, head, rule_text, ".\n");
}

int why_format_rule_unsure(char *buf, size_t len, unsigned line, const char *rule_text,
                           const char *name) {
    /* PLACEHOLDER sentence, see why.h. */
    char head[48], tail[128];
    snprintf(head, sizeof head, "Rule %u in /world/.wfs/rules: ", line);
    snprintf(tail, sizeof tail, ". The label of %.40s is uncertain, so the rule applies to be "
             "safe.\n", name != NULL ? name : "");
    return out_cut(buf, len, head, rule_text, tail);
}

int why_format_rules_failed(char *buf, size_t len, const char *file, unsigned line,
                            const char *reason) {
    /* PLACEHOLDER sentence, see why.h. The reason is the part that may be cut. */
    char head[128];
    if (file == NULL) {
        file = "";
    }
    if (line == 0) {
        snprintf(head, sizeof head, "The site rules in %.64s did not load: ", file);
    } else {
        snprintf(head, sizeof head, "The site rules in %.64s did not load: line %u, ", file, line);
    }
    return out_cut(buf, len, head, reason != NULL ? reason : "",
                   ". Every move is refused until the file is fixed.\n");
}

/* ---- Sentences that had no row in content.md 4.2 (L42). The rows are proposed in 4.2.1. -------
 * Each is the wording its caller used before, moved here word for word; the three the queue
 * wrote without a newline now end in one, as content.md 4.1 asks. */

int why_format_view_ro(char *buf, size_t len) {
    return OUT("Views are read-only. The objects they list are moved by their own path.\n");
}

int why_format_bad_name(char *buf, size_t len) {
    return OUT("The new name is not valid. Names are lower case letters, digits, '-', '_' and "
               "'.', and do not start with a dot.\n");
}

int why_format_not_object(char *buf, size_t len) {
    return OUT("Only objects can be renamed or moved.\n");
}

int why_format_exists(char *buf, size_t len, const char *path) {
    return OUT("%.100s is already there. Names are not overwritten.\n", path != NULL ? path : "");
}

int why_format_into_self(char *buf, size_t len) {
    return OUT("An object cannot be moved into itself.\n");
}

int why_format_judge_silent(char *buf, size_t len) {
    return OUT("A service needed to judge the move did not answer.\n");
}

int why_format_plan_silent(char *buf, size_t len) {
    return OUT("The planner did not answer.\n");
}

int why_format_ctrl_refused(char *buf, size_t len) {
    return OUT("The controller did not accept the move.\n");
}

int why_format_simulate(char *buf, size_t len) {
    return OUT("The mode is simulate. Nothing moves in simulate mode.\n");
}

int why_format_name_taken(char *buf, size_t len, const char *place, const char *name) {
    return OUT("%.120s already has something called %.47s.\n", place != NULL ? place : "",
               name != NULL ? name : "");
}

int why_format_name_invalid(char *buf, size_t len, const char *name) {
    return OUT("%.47s is not a name an object may have.\n", name != NULL ? name : "");
}

int why_format_obstacles(char *buf, size_t len) {
    return OUT("No path was planned: the scene has more obstacles than the planner can hold.\n");
}

int why_format_plan_args(char *buf, size_t len, const char *obj) {
    return OUT("The planner could not read the request to move %.47s. Try the move again.\n",
               obj != NULL ? obj : "");
}

int why_format_plan_long(char *buf, size_t len, const char *obj, double max_s) {
    return OUT("The motion for %.47s takes longer than the %s s one plan can hold.\n",
               obj != NULL ? obj : "", num(max_s).s);
}

/* The actuate sentences read "<path> <tail>.": the path is the place or object with the door or
 * the switch, by its tree name. */
int why_format_door_closed(char *buf, size_t len, const char *path) {
    return OUT("%.192s is closed. Open it first.\n", path != NULL ? path : "");
}

int why_format_door_moving(char *buf, size_t len, const char *path) {
    return OUT("%.192s is moving. Try again in a moment.\n", path != NULL ? path : "");
}

int why_format_switch_on(char *buf, size_t len, const char *path) {
    return OUT("%.192s is running. Switch it off first.\n", path != NULL ? path : "");
}

/* The imagination verdicts. Each says what a simulated placement did; the numbers are what it
 * measured, in the unit the sentence names. */
int why_format_imagine_fall(char *buf, size_t len, const char *obj, const char *dst,
                            double drop_m) {
    return OUT("%.40s would fall off %.40s. A simulated placement dropped it %.0f mm.\n",
               obj, dst, drop_m * 1000.0);
}

int why_format_imagine_tip(char *buf, size_t len, const char *obj, const char *dst,
                           double tilt_deg) {
    return OUT("%.40s would tip over on %.40s. A simulated placement tilted it %.0f degrees.\n",
               obj, dst, tilt_deg);
}

int why_format_imagine_slide(char *buf, size_t len, const char *obj, const char *dst,
                             double moved_m) {
    return OUT("%.40s would slide off its place on %.40s. A simulated placement moved it "
               "%.0f mm.\n", obj, dst, moved_m * 1000.0);
}

int why_format_imagine_roll(char *buf, size_t len, const char *obj, const char *dst,
                            double speed_mps) {
    return OUT("%.40s would keep rolling on %.40s. It was still moving at %.0f mm/s after a "
               "simulated placement.\n", obj, dst, speed_mps * 1000.0);
}

int why_format_imagine_disturb(char *buf, size_t len, const char *obj, const char *dst,
                               const char *other) {
    return OUT("Placing %.40s on %.40s would disturb %.40s in a simulated placement.\n",
               obj, dst, other);
}

int why_format_perm_object(char *buf, size_t len, const char *obj, const char *owner,
                           const char *group, unsigned mode, const char *user,
                           const char *groups) {
    return OUT("%s belongs to %s:%s with mode %04o. You are %s (groups: %s).\n",
               obj, owner, group, mode & 07777u, user, groups);
}

int why_format_perm_dest(char *buf, size_t len, const char *place, const char *owner,
                         const char *group, const char *user, const char *groups) {
    return OUT("%s is writable by %s:%s only. You are %s (groups: %s).\n",
               place, owner, group, user, groups);
}

int why_format_queue_full(char *buf, size_t len, unsigned waiting, unsigned max) {
    return OUT("%u moves are waiting. The limit is %u.\n", waiting, max);
}

int why_format_reach_object(char *buf, size_t len, const char *obj, double dist_m, double reach_m) {
    return OUT("%s is %s m from the arm's base. The arm reaches %s m.\n",
               obj, num(dist_m).s, num(reach_m).s);
}

int why_format_reach_dest(char *buf, size_t len, const char *place, double dist_m, double reach_m) {
    return OUT("%s is %s m from the arm's base. The arm reaches %s m.\n",
               place, num(dist_m).s, num(reach_m).s);
}

int why_format_no_path(char *buf, size_t len, const char *src, const char *dst, double budget_s) {
    return OUT("No collision-free path was found from %s to %s within %s s.\n",
               src, dst, num(budget_s).s);
}

int why_format_reach(char *buf, size_t len, const char *name, int is_dest, const double p_base[3],
                     double reach_m) {
    if (p_base == NULL) {
        return -1;                      /* a caller bug: no sentence is invented for it */
    }
    double dist = sqrt(p_base[0] * p_base[0] + p_base[1] * p_base[1] + p_base[2] * p_base[2]);
    return is_dest ? why_format_reach_dest(buf, len, name, dist, reach_m)
                   : why_format_reach_object(buf, len, name, dist, reach_m);
}

int why_format_path(char *buf, size_t len, const char *src, const char *dst, double budget_s) {
    return why_format_no_path(buf, len, src, dst, budget_s);
}

int why_format_no_grasp(char *buf, size_t len, const char *obj, unsigned candidates) {
    return OUT("No safe way to grip %s was found from %u candidates.\n", obj, candidates);
}

int why_format_not_place(char *buf, size_t len, const char *dst) {
    return OUT("%s is not a place. Objects can be moved only into places.\n", dst);
}

int why_format_no_create(char *buf, size_t len) {
    return OUT("New objects cannot be created by writing. Objects appear when the camera sees "
               "them.\n");
}

int why_format_no_delete(char *buf, size_t len) {
    return OUT("Objects cannot be deleted. To take something out of use, move it to a place set "
               "aside for that.\n");
}

int why_format_no_copy(char *buf, size_t len, const char *obj) {
    return OUT("Objects cannot be copied. There is only one %s.\n", obj);
}

int why_format_fixed_place(char *buf, size_t len, const char *place) {
    return OUT("%s is a fixed place and cannot be moved.\n", place);
}

int why_format_slipped(char *buf, size_t len, const char *obj, const char *where) {
    return OUT("%s was released early. It is now at %s.\n", obj, where);
}

int why_format_not_confirmed(char *buf, size_t len, const char *obj, const char *place,
                             double t_s, const char *where) {
    return OUT("The move finished but the camera did not see %s in %s within %s s. It is now "
               "at %s.\n", obj, place, num(t_s).s, where);
}

int why_format_lost(char *buf, size_t len, const char *obj) {
    return OUT("%s was not seen after the move. Check the bench.\n", obj);
}

int why_format_driver_fault(char *buf, size_t len, const char *time_hms) {
    return OUT("The arm stopped responding at %s. The arm is holding position.\n", time_hms);
}

int why_format_quota(char *buf, size_t len, const char *user, const char *obj, double used_kg,
                     double limit_kg, double mass_kg) {
    return OUT("%s has moved %s kg in the last hour. The limit is %s kg an hour and %s adds "
               "%s kg.\n", user, num(used_kg).s, num(limit_kg).s, obj, num(mass_kg).s);
}

int why_format_quota_full(char *buf, size_t len, unsigned users) {
    return OUT("The quota ledger holds %u users who have all moved parts in the last hour. "
               "Try again later.\n", users);
}
