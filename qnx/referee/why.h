/* qnx/referee/why.h -- refusal sentences, word for word from docs/content.md section 4.2.
 *
 * Every builder writes one sentence into a caller buffer (WFS_WHY_LEN is the usual size) and
 * returns the length that fits, or -1 if buf is NULL or len is 0. The sentence ends with a
 * full stop and one newline (content.md 4.1). Output is ASCII (content.md 13).
 *
 * Numbers are shown with two significant figures and never fewer than 0 decimals, always with
 * a point: 3.1, 3.0, 0.85, 22, 150 (content.md 4.1 allows at most three; the examples in 4.3
 * show two). Callers pass SI values (kg, m, s); the builders convert to the unit the sentence
 * names (mm where the sentence says mm), so a caller never converts.
 *
 * Names: an object by its short tree name ("gear"), a place by its tree path without the
 * /world/ prefix ("shelf/top"). Pure: no QNX call, no allocation.
 */
#ifndef WFS_WHY_H
#define WFS_WHY_H

#include <stddef.h>

/* Formats v with two significant figures into buf (at least 24 bytes). Exposed for tests. */
void why_format_number(char *buf, size_t len, double v);

/* ---- Referee, checks 1 to 13 ------------------------------------------------------------ */

int why_format_observe(char *buf, size_t len);
int why_format_stopped(char *buf, size_t len, const char *time_hms);
int why_format_scene_stale(char *buf, size_t len, double age_s, double limit_s);
int why_format_not_visible(char *buf, size_t len, const char *obj, double age_s);
int why_format_pos_uncertain(char *buf, size_t len, const char *obj);
int why_format_busy_job(char *buf, size_t len, const char *obj, unsigned job_id);
/* PLACEHOLDER: content.md 4.2 has no sentence for an object reserved by flock(). This one
 * follows the voice of the other EBUSY rows until content.md gets a row for it. */
int why_format_locked(char *buf, size_t len, const char *obj, unsigned pid);
/* PLACEHOLDER: no sentence in content.md 4.2 for an id that vanished from the scene between
 * the tree's path lookup and the referee's. kind is "object" or "place". */
int why_format_missing(char *buf, size_t len, const char *kind, unsigned id);
/* PLACEHOLDER: no sentence in content.md 4.2 for a flat but fragile support. */
int why_format_fragile_support(char *buf, size_t len, const char *place);
/* PLACEHOLDER (L10: content.md 4.2 has no row): a camera without depth gave the object's
 * footprint but not its height (shm.h, height_unknown). What is refused is named by action; name
 * is the object whose height is unknown (the destination's path for the first two). */
typedef enum {
    WHY_HU_STACK_ON,    /* "stacking onto it": its top is not known                  */
    WHY_HU_PLACE_IN,    /* "placing anything in it": a container, depth of opening unknown */
    WHY_HU_FIT,         /* "fitting it into a container": the mover is the unknown one */
    WHY_HU_STAND        /* "standing it on a surface": the mover, too thin for its bound */
} why_hu_action_e;
int why_format_height_unknown(char *buf, size_t len, const char *name, why_hu_action_e action);
/* mass_kg: the object's mass; estimated: 1 for prior or vlm mass, 0 for measured;
 * treated_kg: mass after the margin; limit_kg: the arm's limit at that reach. */
int why_format_too_heavy(char *buf, size_t len, const char *obj, double mass_kg, int estimated,
                         double treated_kg, double limit_kg);
/* D-119, D-122, content.md 4.2 "Fragile, over the fragile mass cap": mass_kg is the object's own
 * mass, limit_kg the cap (WFS_FRAGILE_MASS_MAX_KG); both are shown in grams. */
int why_format_fragile_heavy(char *buf, size_t len, const char *obj, double mass_kg,
                             double limit_kg);
int why_format_too_wide(char *buf, size_t len, const char *obj, double width_m, double max_m);
int why_format_on_top(char *buf, size_t len, const char *other, const char *obj);
int why_format_no_room(char *buf, size_t len, const char *obj, const char *place,
                       double margin_m, double clear_m);
int why_format_no_fit(char *buf, size_t len, const char *obj, const char *place,
                      double height_m, double max_m);
int why_format_unstable(char *buf, size_t len, const char *obj, const char *place,
                        double over_m, double margin_m);
int why_format_load_limit(char *buf, size_t len, const char *place, double now_kg,
                          double limit_kg, const char *obj, double adds_kg);
/* rule_text is the stored, whitespace-collapsed rule line, up to 255 characters; no trailing
 * full stop. When buf is too short the rule text is cut and ends in "...", so the sentence
 * still ends in a full stop and a newline. */
int why_format_rule(char *buf, size_t len, unsigned line, const char *rule_text);
/* PLACEHOLDER: no sentence in content.md 4.2 for a class rule that fired because the label of
 * the moved object is uncertain (SEC-01: an uncertain label counts as a match). Same shape as
 * why_format_rule plus one sentence. */
int why_format_rule_unsure(char *buf, size_t len, unsigned line, const char *rule_text,
                           const char *name);
/* PLACEHOLDER: no sentence in content.md 4.2 for a rules file that did not load (SEC-06; the
 * referee then refuses every move). file is the name given to rules_load(), line is 1-based or
 * 0 when the whole file is at fault, reason is rules_error_text(code). */
int why_format_rules_failed(char *buf, size_t len, const char *file, unsigned line,
                            const char *reason);

/* ---- Sentences that had no row in content.md 4.2 (L42; rows proposed in 4.2.1) -------------
 * Each is the wording its caller wrote before, word for word, so the caller changes and the
 * sentence does not. PLACEHOLDER until content.md 4.2 takes the rows. */

/* wfs-tree, rename and create (connect.c). */
int why_format_view_ro(char *buf, size_t len);              /* EROFS: a write into a view        */
int why_format_bad_name(char *buf, size_t len);             /* EINVAL: the new name is not valid */
int why_format_not_object(char *buf, size_t len);           /* EPERM: a place cannot be renamed  */
int why_format_exists(char *buf, size_t len, const char *path);  /* EEXIST, path as typed        */
int why_format_into_self(char *buf, size_t len);            /* EINVAL: into its own subtree      */
/* wfs-tree, the move queue (queue.c): a peer that does not answer, a refusal by the controller,
 * and a mode that went to simulate while the move waited. These end in a newline; the queue's
 * own copies did not. */
int why_format_judge_silent(char *buf, size_t len);         /* EIO: the referee did not answer   */
int why_format_plan_silent(char *buf, size_t len);          /* EIO: the planner did not answer   */
int why_format_ctrl_refused(char *buf, size_t len);         /* EIO or EBUSY: wfs-ctrl said no    */
int why_format_simulate(char *buf, size_t len);             /* EROFS: simulate mode              */
/* The whole-world what-if and commit (qnx/whatif). place is the destination's path, name the
 * name the object would have there. */
int why_format_name_taken(char *buf, size_t len, const char *place, const char *name); /* EEXIST */
int why_format_name_invalid(char *buf, size_t len, const char *name);                  /* EINVAL */
int why_format_obstacles(char *buf, size_t len);            /* EHOSTUNREACH: too many obstacles  */
/* wfs-plan: a request it cannot read (EINVAL), and a motion longer than one plan holds (EFBIG;
 * max_s is the longest motion one plan holds, seconds). */
int why_format_plan_args(char *buf, size_t len, const char *obj);
int why_format_plan_long(char *buf, size_t len, const char *obj, double max_s);
/* Doors and switches (check 4, EBUSY; qnx/referee/actuate.c keeps its own copy until its owner
 * switches it): path is the tree name of the place or object that has the door or the switch. */
int why_format_door_closed(char *buf, size_t len, const char *path);
int why_format_door_moving(char *buf, size_t len, const char *path);
int why_format_switch_on(char *buf, size_t len, const char *path);
/* Imagination (qnx/imagine), ENOSPC at the stability check: what a simulated placement did.
 * Metres, degrees and metres per second in; the sentence names millimetres. */
int why_format_imagine_fall(char *buf, size_t len, const char *obj, const char *dst,
                            double drop_m);
int why_format_imagine_tip(char *buf, size_t len, const char *obj, const char *dst,
                           double tilt_deg);
int why_format_imagine_slide(char *buf, size_t len, const char *obj, const char *dst,
                             double moved_m);
int why_format_imagine_roll(char *buf, size_t len, const char *obj, const char *dst,
                            double speed_mps);
int why_format_imagine_disturb(char *buf, size_t len, const char *obj, const char *dst,
                               const char *other);

/* ---- Tree and planner rows of content.md 4.2, here so every sentence lives in one file --- */

int why_format_perm_object(char *buf, size_t len, const char *obj, const char *owner,
                           const char *group, unsigned mode, const char *user,
                           const char *groups);
int why_format_perm_dest(char *buf, size_t len, const char *place, const char *owner,
                         const char *group, const char *user, const char *groups);
int why_format_queue_full(char *buf, size_t len, unsigned waiting, unsigned max);
int why_format_reach_object(char *buf, size_t len, const char *obj, double dist_m, double reach_m);
int why_format_reach_dest(char *buf, size_t len, const char *place, double dist_m, double reach_m);
int why_format_no_path(char *buf, size_t len, const char *src, const char *dst, double budget_s);

/* For wfs-plan, when IK finds no pose for a waypoint (check 14, errno ERANGE) or no collision-free
 * path exists (check 15, EHOSTUNREACH; errmap.h gives both). They are the rows above behind one
 * call each, so the planner needs no referee state. why_format_reach: name is the object's or the
 * place's tree name, is_dest picks the row, p_base is the waypoint in the base frame (the arm's
 * base is its origin, so the distance is |p_base|), reach_m the arm's reach. why_format_path:
 * src and dst are tree paths, budget_s the planning time that was spent. A NULL p_base or buf
 * returns -1. */
int why_format_reach(char *buf, size_t len, const char *name, int is_dest, const double p_base[3],
                     double reach_m);
int why_format_path(char *buf, size_t len, const char *src, const char *dst, double budget_s);
int why_format_no_grasp(char *buf, size_t len, const char *obj, unsigned candidates);
int why_format_not_place(char *buf, size_t len, const char *dst);
int why_format_no_create(char *buf, size_t len);
int why_format_no_delete(char *buf, size_t len);
int why_format_no_copy(char *buf, size_t len, const char *obj);
int why_format_fixed_place(char *buf, size_t len, const char *place);
int why_format_slipped(char *buf, size_t len, const char *obj, const char *where);
int why_format_not_confirmed(char *buf, size_t len, const char *obj, const char *place,
                             double t_s, const char *where);
int why_format_lost(char *buf, size_t len, const char *obj);
int why_format_driver_fault(char *buf, size_t len, const char *time_hms);

/* Check 16, the kilograms-per-hour quota (P1-12, quota.h). PLACEHOLDER sentences: content.md 4.2
 * has no row for them yet; these are the ones proposed. "<user> has moved <used> kg in the last
 * hour. The limit is <limit> kg an hour and <obj> adds <mass> kg." and, for a ledger that has no
 * room to remember another user, "The quota ledger holds <users> users ...". */
int why_format_quota(char *buf, size_t len, const char *user, const char *obj, double used_kg,
                     double limit_kg, double mass_kg);
int why_format_quota_full(char *buf, size_t len, unsigned users);

#endif /* WFS_WHY_H */
