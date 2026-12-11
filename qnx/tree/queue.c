/* qnx/tree/queue.c -- the move pipeline of FS-47: referee, queue, plan, execute, verify.
 * PROTECTED neighbour (tree/connect.c calls it).
 *
 * One physical move runs at a time (FS-114); waiting moves are ordered by caller priority, then
 * arrival (FS-115, tl_queue_*). The calling thread blocks the whole time (FS-48); every other read
 * goes on (FS-113). The job of a move walks the states of queue_logic.h: parked while it waits,
 * planning while it is judged and planned again for its turn (FS-116), moving while the arm runs,
 * verifying while the camera looks. It ends once (I-10) in `finish`, which also writes the audit
 * line, the last line of .wfs/status and the events, and says whether the client is still there.
 *
 * Nothing before the arm is told to move may leave motion behind (FS-50): every path up to the
 * execute request ends the job as refused.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "../imagine/imagine.h"          /* P1-5: a physics rollout of an approved placement */
#include "tl_log.h"
#include "tree.h"
#include "move_gate.h"
#include "views_logic.h"
#include "../scene/scene_hand.h"      /* scene_hand_fresh: the hand-present flag */
#include "../referee/why.h"             /* every sentence of content.md 4.2 (CLAUDE.md 4.2) */

/* What one run of the pipeline knows. It lives on the stack of the handler thread. */
typedef struct {
    tree_ctx_t *c;
    const tl_cred_t *cr;
    const tree_move_req_t *rq;
    uint32_t ticket;                  /* the job in the queue; 0 until it is queued */
    int plan_only;                    /* simulate mode or a dry run: judge and plan, nothing else */
    int started;                      /* the arm was told to move: a later error is a failure */
    wfs_pose_t placement;             /* where the referee put it */
    double speed_frac;                /* how fast the referee allows it */
    wfs_msg_plan_reply_t plan;
    char rule[WFS_CHECK_LEN];         /* the check that refused, for the audit */
} run_t;

static const char *name_of(const wfs_scene_t *s, uint32_t id) {
    for (uint32_t i = 0; i < s->n_objects; i++) {
        if (s->objects[i].id == id) return s->objects[i].name;
    }
    for (uint32_t i = 0; i < s->n_places; i++) {
        if (s->places[i].id == id) return s->places[i].name;
    }
    return "?";
}

/* Where an object is now, as a path below /world: "shelf/upper/gear". "" when it is not in the
 * scene (the camera lost it) or no chain of places leads to it. */
static void where_is(const wfs_scene_t *s, uint32_t id, char *out, size_t cap) {
    char full[TL_MAX_PATH];
    out[0] = '\0';
    for (uint32_t i = 0; i < s->n_objects; i++) {
        if (s->objects[i].id != id) continue;
        if (s->objects[i].state != ST_LOST && views_target(s, (int)i, full, sizeof full) > 0 &&
            strncmp(full, "/world/", 7) == 0) {
            snprintf(out, cap, "%s", full + 7);
        }
        return;
    }
}

/* The time the stop was set, local, "HH:MM:SS"; "" when it is not known (content.md 4.2). */
static void stop_hms(tree_ctx_t *c, char *out, size_t cap) {
    wfs_civil_t civ;
    uint32_t ms;
    uint64_t t_ns = tree_stop_wall_ns(c);
    out[0] = '\0';
    if (t_ns != 0 && tree_civil_of(t_ns, &civ, &ms) == 0) {
        snprintf(out, cap, "%02d:%02d:%02d", civ.hour, civ.min, civ.sec);
    }
}

/* The stop is set: the sentence with the time of the stop. */
static void why_stopped(tree_ctx_t *c, uint32_t uid) {
    char why[WFS_WHY_LEN], hms[WFS_TIME_LEN];
    stop_hms(c, hms, sizeof hms);
    why_format_stopped(why, sizeof why, hms[0] != '\0' ? hms : "an earlier time");
    tree_why_set(c, uid, why);
}

/* ---- pulse from wfs-ctrl ---------------------------------------------------------------- */

int tree_on_exec_done(message_context_t *mctp, int code, unsigned flags, void *handle) {
    (void)code; (void)flags;
    tree_ctx_t *c = handle;
    pthread_mutex_lock(&c->lock);
    // VERIFY IN QNX 8.0: the pulse value reaches the handler as mctp->msg->pulse.value.sival_int
    c->exec_result = mctp->msg->pulse.value.sival_int;
    c->exec_seq++;
    pthread_cond_broadcast(&c->cv);
    pthread_mutex_unlock(&c->lock);
    return 0;
}

/* ---- the client goes away (FS-119) -------------------------------------------------------- */

/* Called by the unblock handler of connect.c with the receive id of a client that was interrupted
 * or killed while its rename blocks. The job is not stopped: a move already under way finishes
 * with the object put down safely, a move still waiting is cancelled at its turn. Only its reply
 * is gone (the caller sends the one the client gets, an interrupted error). */
int tree_move_unblock(tree_ctx_t *c, int rcvid) {
    pthread_mutex_lock(&c->lock);
    int found = tl_queue_orphan_client(&c->queue, rcvid);
    if (found) pthread_cond_broadcast(&c->cv);           /* a parked job notices at once */
    pthread_mutex_unlock(&c->lock);
    return found;
}

/* ---- the steps -------------------------------------------------------------------------- */

/* PLACEHOLDER: the three sentences below, for a peer that does not answer or a controller that
 * refuses, have no row in content.md 4.2; qnx/referee/why.c should own them. Every other
 * sentence of this file comes from why.c. */

static void fill_judge(wfs_msg_judge_req_t *j, const run_t *r, int dry_run) {
    tree_ctx_t *c = r->c;
    memset(j, 0, sizeof *j);
    wfs_hdr_init(&j->hdr, WFS_MSG_JUDGE_REQ, 0);
    j->object_id = r->rq->obj_id;
    j->dst_id = r->rq->dst_id;
    j->uid = r->cr->uid;
    j->gid = r->cr->gid;
    j->caller_pid = r->cr->pid;
    j->flags = dry_run ? WFS_REQ_F_DRY_RUN : 0;
    /* The referee's checks read the world from these bits (ipc.h v2). The tree has already
     * answered observe mode and the stop for a real move, so a dry run is judged as if the world
     * takes moves and the stop is not latched: the question is whether the move would be allowed. */
    pthread_mutex_lock(&c->lock);
    uint32_t mode = c->mode;                             /* read under the lock, as precheck does */
    uint32_t running = c->exec_job;
    pthread_mutex_unlock(&c->lock);
    if (dry_run || mode != TREE_MODE_OBSERVE) j->flags |= WFS_REQ_F_ACT;
    if (!dry_run && tree_stop_latched(c)) {
        j->flags |= WFS_REQ_F_STOPPED;
        stop_hms(c, j->estop_time, sizeof j->estop_time);
    }
    if (running != 0) {                                  /* FS-114: the sentence names the job */
        j->flags |= WFS_REQ_F_BUSY;
        j->active_job_id = running;
    }
    /* WFS_REQ_F_HAND_PRESENT: wfs-eyes' hand verdict, debounced by wfs-scene into the scene block.
     * A flag older than WFS_HAND_FRESH_MS (eyes stopped, scene stopped) counts as no hand. A
     * snapshot that cannot be read leaves it clear, as for every other scene-derived bit. */
    wfs_scene_t *hs = malloc(sizeof *hs);
    if (hs != NULL && tree_snapshot(c, hs) == 0 && scene_hand_fresh(hs, tree_mono_ns())) {
        j->flags |= WFS_REQ_F_HAND_PRESENT;
    }
    free(hs);
    j->ngroups = r->cr->ngroups;
    memcpy(j->groups, r->cr->groups, sizeof j->groups);
}

/* ---- imagination (P1-5) ---------------------------------------------------------------- */

/* One request to the host's imagination service and its one reply, on a UDP socket of this call's
 * own, so handler threads share nothing. 0 with *rp filled, else -1: no host address, no socket,
 * no reply inside WFS_IMAGINE_WAIT_MS. The caller keeps the geometric verdict then. */
static int imagine_ask(const wfs_msg_imagine_req_t *rq, wfs_msg_imagine_reply_t *rp) {
    const char *host = getenv("WFS_HOST_ADDR");       /* the plant's address, as wfs-armdrv reads it */
    const char *port_env = getenv("WFS_IMAGINE_PORT");
    long port = port_env != NULL ? strtol(port_env, NULL, 10) : WFS_IMAGINE_PORT;
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons((uint16_t)port);
    if (host == NULL || port <= 0 || port > 65535 || inet_pton(AF_INET, host, &to.sin_addr) != 1)
        return -1;
    // VERIFY IN QNX 8.0: wfs-tree may open a UDP socket under worldfs.secpol (no network rule today)
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    int got = -1;
    // VERIFY IN QNX 8.0: connect() on a UDP socket fixes the peer, so recv() drops anyone else's
    if (connect(fd, (const struct sockaddr *)&to, sizeof to) == 0 &&
        send(fd, rq, sizeof *rq, 0) == (ssize_t)sizeof *rq) {
        uint64_t end_ns = tree_mono_ns() + (uint64_t)WFS_IMAGINE_WAIT_MS * 1000000u;
        for (;;) {
            uint64_t now_ns = tree_mono_ns();
            if (now_ns >= end_ns) break;
            struct pollfd pf = { .fd = fd, .events = POLLIN };
            // VERIFY IN QNX 8.0: poll() on a UDP socket returns on a datagram or after the timeout
            int n = poll(&pf, 1, (int)((end_ns - now_ns + 999999u) / 1000000u));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            ssize_t len = recv(fd, rp, sizeof *rp, 0);
            if (len == (ssize_t)sizeof *rp) { got = 0; break; }    /* any other size: not ours */
        }
    }
    close(fd);
    return got;
}

/* After the referee's yes: is the placement risky (imagine_risk), and if so, does a physics rollout
 * on the host keep the object where it was put? The rollout only turns a yes into a refusal
 * (ENOSPC, check "stability", one sentence); no answer, or a placement not worth a rollout, keeps
 * the referee's yes. */
static int imagine_gate(run_t *r) {
    tree_ctx_t *c = r->c;
    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return 0;
    int err = 0;
    if (tree_snapshot(c, snap) == 0 &&
        imagine_risk(snap, r->rq->obj_id, r->rq->dst_id, &r->placement) != 0) {
        wfs_msg_imagine_req_t rq;
        wfs_msg_imagine_reply_t rp;
        wfs_imagine_verdict_t v;
        uint32_t req_id = (uint32_t)(tree_mono_ns() / 1000u);
        if (imagine_build(snap, r->rq->obj_id, r->rq->dst_id, &r->placement, req_id, &rq) == 0 &&
            imagine_ask(&rq, &rp) == 0 &&
            imagine_judge(snap, &rq, &rp, &v) == IMAGINE_REFUSED) {
            snprintf(r->rule, sizeof r->rule, "%s", v.check);
            tree_why_set(c, r->cr->uid, v.why);
            err = v.err;
        }
    }
    free(snap);
    return err;
}

/* The referee: does any rule or limit forbid it? Read-only, so it can run before the queue. */
static int judge(run_t *r, int dry_run) {
    tree_ctx_t *c = r->c;
    wfs_msg_judge_req_t jr;
    wfs_msg_judge_reply_t jp;
    fill_judge(&jr, r, dry_run);
    int err = tree_send(c->referee_coid, &jr, sizeof jr, &jp, sizeof jp);
    if (err) {
        tree_why_set(c, r->cr->uid, "A service needed to judge the move did not answer.");
        return EIO;
    }
    if (jp.err) {
        snprintf(r->rule, sizeof r->rule, "%s", jp.check);
        tree_why_set(c, r->cr->uid, jp.why);
        return jp.err;
    }
    r->placement = jp.placement;
    r->speed_frac = jp.speed_frac;
    return imagine_gate(r);                              /* P1-5: the geometric yes, then a rollout */
}

/* The planner: a path for the arm. A real plan fills a trajectory slot, so it runs only when the
 * job has its turn; a dry run publishes none (AT-N8). */
static int plan(run_t *r, int dry_run) {
    tree_ctx_t *c = r->c;
    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return ENOMEM;
    uint32_t keepout = tree_snapshot(c, snap) == 0 ? tl_keepout_mask(snap, r->cr) : 0;
    free(snap);

    wfs_msg_plan_req_t pr;
    memset(&pr, 0, sizeof pr);
    wfs_hdr_init(&pr.hdr, WFS_MSG_PLAN_REQ, 0);
    pr.object_id = r->rq->obj_id;
    pr.dst_id = r->rq->dst_id;
    pr.flags = dry_run ? WFS_REQ_F_DRY_RUN : 0;
    pr.keepout_places = keepout;
    pr.placement = r->placement;
    pr.speed_frac = r->speed_frac;
    int err = tree_send(c->plan_coid, &pr, sizeof pr, &r->plan, sizeof r->plan);
    if (err) {
        tree_why_set(c, r->cr->uid, "The planner did not answer.");
        return EIO;
    }
    if (r->plan.err) {
        tree_why_set(c, r->cr->uid, r->plan.why);
        return r->plan.err;
    }
    return 0;
}

static int exec_error(int result) {
    switch (result) {
    case WFS_EXEC_OK:      return 0;
    case WFS_EXEC_ESTOP:   return ECANCELED;
    default:               return EIO;      /* fault, grasp failure, tracking error (FS-104) */
    }
}

/* The arm did not finish (content.md 4.2: Slipped, Driver fault). A drop or a lost grip leaves the
 * object somewhere: the scene says where; the arm itself stopped answering otherwise. */
static void why_exec_failed(run_t *r, int result) {
    tree_ctx_t *c = r->c;
    char why[WFS_WHY_LEN], where[TL_MAX_PATH] = "";
    if (result == WFS_EXEC_FAULT) {
        char hms[16] = "an earlier time";
        wfs_civil_t civ;
        uint32_t ms;
        if (tree_civil_of(tree_now_ns(), &civ, &ms) == 0) {
            snprintf(hms, sizeof hms, "%02d:%02d:%02d", civ.hour, civ.min, civ.sec);
        }
        why_format_driver_fault(why, sizeof why, hms);
    } else {
        wfs_scene_t *snap = malloc(sizeof *snap);
        const char *oname = "the object";
        if (snap != NULL && tree_snapshot(c, snap) == 0) {
            oname = name_of(snap, r->rq->obj_id);
            where_is(snap, r->rq->obj_id, where, sizeof where);
        }
        if (where[0] != '\0') {
            why_format_slipped(why, sizeof why, oname, where);
        } else {
            why_format_lost(why, sizeof why, oname);
        }
        free(snap);
    }
    tree_why_set(c, r->cr->uid, why);
}

/* The controller runs the trajectory; its EXEC_DONE pulse says how it ended. */
static int run_exec(run_t *r) {
    tree_ctx_t *c = r->c;
    pthread_mutex_lock(&c->lock);
    uint32_t seq0 = c->exec_seq;
    pthread_mutex_unlock(&c->lock);

    wfs_msg_exec_req_t er;
    wfs_msg_status_t ep;
    memset(&er, 0, sizeof er);
    wfs_hdr_init(&er.hdr, WFS_MSG_EXEC_REQ, 0);
    er.handle = r->plan.handle;
    er.object_id = r->rq->obj_id;
    int err = tree_send(c->ctrl_coid, &er, sizeof er, &ep, sizeof ep);
    if (err == 0) err = ep.err;
    if (err) {                                           /* not accepted: no motion (FS-50) */
        tree_why_set(c, r->cr->uid, "The controller did not accept the move.");
        return err == EBUSY ? EBUSY : EIO;
    }
    r->started = 1;
    pthread_mutex_lock(&c->lock);
    c->exec_job = r->ticket;
    pthread_mutex_unlock(&c->lock);

    struct timespec until;
    // VERIFY IN QNX 8.0: the default clock of pthread_cond_timedwait() is not on the page (NOT-IN-
    // DOCS); main.c sets the condvar to CLOCK_MONOTONIC, so the deadline is read from it here
    clock_gettime(CLOCK_MONOTONIC, &until);
    double wait_s = r->plan.duration_s + WFS_TREE_EXEC_SLACK_S;
    until.tv_sec += (time_t)wait_s;
    until.tv_nsec += (long)((wait_s - (double)(time_t)wait_s) * 1e9);
    if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }

    int rc = 0;
    pthread_mutex_lock(&c->lock);
    while (c->exec_seq == seq0 && rc == 0) rc = pthread_cond_timedwait(&c->cv, &c->lock, &until);
    int result = c->exec_seq != seq0 ? c->exec_result : WFS_EXEC_FAULT;
    c->exec_job = 0;
    pthread_mutex_unlock(&c->lock);

    err = exec_error(result);
    if (err == ECANCELED) {
        why_stopped(c, r->cr->uid);
    } else if (err) {
        why_exec_failed(r, result);
    }
    return err;
}

/* The camera must see the object where it was put (FS-49). */
static int verify(run_t *r) {
    tree_ctx_t *c = r->c;
    wfs_msg_verify_req_t vr;
    wfs_msg_verify_reply_t vp;
    memset(&vr, 0, sizeof vr);
    memset(&vp, 0, sizeof vp);                           /* a peer that fails leaves it untouched */
    wfs_hdr_init(&vr.hdr, WFS_MSG_VERIFY_REQ, 0);
    vr.object_id = r->rq->obj_id;
    vr.expected_parent = r->rq->dst_id;
    vr.expected = r->placement;
    int err = tree_send(c->scene_coid, &vr, sizeof vr, &vp, sizeof vp);
    if (err == 0 && vp.confirmed) return 0;

    char why[WFS_WHY_LEN], where[TL_MAX_PATH] = "";
    wfs_scene_t *snap = malloc(sizeof *snap);
    const char *oname = "the object", *pname = "the place";
    if (snap != NULL && tree_snapshot(c, snap) == 0) {
        oname = name_of(snap, r->rq->obj_id);
        pname = name_of(snap, r->rq->dst_id);
        where_is(snap, r->rq->obj_id, where, sizeof where);
    }
    if (where[0] != '\0') {                              /* seen, but not where it was put */
        why_format_not_confirmed(why, sizeof why, oname, pname,
                                 (double)WFS_VERIFY_TIMEOUT_MS / 1000.0, where);
    } else {                                             /* not seen at all */
        why_format_lost(why, sizeof why, oname);
    }
    free(snap);
    tree_why_set(c, r->cr->uid, why);
    return EIO;                                                          /* FS-51, FS-104 */
}

/* FS-52: the destination name differs from the object's own, so the move also renames it. The
 * move already succeeded; a refused rename is logged and shown, and does not undo it. */
static void relabel_after(run_t *r) {
    tree_ctx_t *c = r->c;
    wfs_msg_rename_req_t rq;
    wfs_msg_status_t rp;
    memset(&rq, 0, sizeof rq);
    wfs_hdr_init(&rq.hdr, WFS_MSG_RENAME_REQ, 0);
    rq.object_id = r->rq->obj_id;
    rq.user_named = 1;                                                   /* FS-58 */
    snprintf(rq.name, sizeof rq.name, "%s", r->rq->new_name);
    int err = tree_send(c->scene_coid, &rq, sizeof rq, &rp, sizeof rp);
    if (err == 0) err = rp.err;
    tree_audit(c, r->cr, "rename", r->rq->src, r->rq->dst, err, NULL, 0);
    if (err) tree_event_refused(c, err, r->rq->dst);
}

/* ---- the whole move --------------------------------------------------------------------- */

/* The refusals that need no referee: the mode, the stop, a stale scene, a full queue. A dry run
 * (.wfs/plan) is a question, not a write: it is allowed in observe mode and while stopped; a stale
 * scene would make its answer wrong, so that check stays. */
static int precheck(run_t *r) {
    tree_ctx_t *c = r->c;
    uint32_t uid = r->cr->uid;
    int dry_run = r->rq->dry_run;
    pthread_mutex_lock(&c->lock);
    uint32_t mode = c->mode;
    uint32_t waiting = tl_queue_length(&c->queue);
    pthread_mutex_unlock(&c->lock);
    char why[WFS_WHY_LEN];
    if (mode == TREE_MODE_OBSERVE && !dry_run) {
        why_format_observe(why, sizeof why);
        tree_why_set(c, uid, why);
        return EROFS;
    }
    if (tree_stop_latched(c) && !dry_run) {
        why_stopped(c, uid);
        return ECANCELED;
    }
    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return ENOMEM;
    int torn = tree_snapshot(c, snap) != 0;
    int bad = torn || tree_scene_stale(snap);
    /* A torn or version-mismatched copy has no frame time: report the limit as the age. */
    double age = torn ? (double)WFS_STALE_LIMIT_NS / 1e9
                      : (double)(tree_mono_ns() - snap->t_frame_ns) / 1e9;
    if (bad) {                                                           /* FS-117 */
        free(snap);
        why_format_scene_stale(why, sizeof why, age, (double)WFS_STALE_LIMIT_NS / 1e9);
        tree_why_set(c, uid, why);
        return ESTALE;
    }
    uint32_t holder = 0;                                                 /* FS-70 */
    if (tree_lock_check_move(c, snap, r->rq->obj_id, r->cr->pid, &holder) != 0) {
        why_format_locked(why, sizeof why, name_of(snap, r->rq->obj_id), holder);
        free(snap);
        tree_why_set(c, uid, why);
        return EBUSY;
    }
    free(snap);
    if (!dry_run && waiting >= WFS_TREE_QUEUE_MAX_WAITING) {
        why_format_queue_full(why, sizeof why, (unsigned)waiting, WFS_TREE_QUEUE_MAX_WAITING);
        tree_why_set(c, uid, why);
        return EBUSY;
    }
    return 0;
}

/* The end of every path: the job ends once, then the record is written (audit, last line,
 * events), then the caller learns the outcome. Returns what the handler returns. */
static int finish(run_t *r, job_state_e terminal, int err, uint64_t t0) {
    tree_ctx_t *c = r->c;
    const tree_move_req_t *rq = r->rq;
    int reply = QUEUE_REPLY;
    if (r->ticket != 0) {
        pthread_mutex_lock(&c->lock);
        reply = tl_queue_end(&c->queue, r->ticket, terminal, err);
        if (reply < 0) {                               /* a step out of order: never leave the job */
            fprintf(stderr, "wfs-tree: queue job %u cannot end as %d (%d)\n", (unsigned)r->ticket,
                    (int)terminal, reply);
            reply = tl_queue_end(&c->queue, r->ticket, JOB_FAILED, err != 0 ? err : EIO);
            if (err == 0) err = EIO;
        }
        pthread_cond_broadcast(&c->cv);                /* the next job may start */
        pthread_mutex_unlock(&c->lock);
    }
    if (err == 0 && rq->new_name != NULL && !r->plan_only) relabel_after(r);   /* FS-52 */

    if (!rq->dry_run) {                                /* a question is not logged (FS-120) */
        const char *op = r->plan_only ? "simulate" : "mv";
        uint32_t dur_ms = (uint32_t)((tree_now_ns() - t0) / 1000000ULL);
        tree_audit(c, r->cr, op, rq->src, rq->dst, err, r->rule[0] ? r->rule : NULL, dur_ms);
        tree_last_set(c, r->cr, op, rq->src, rq->dst, err, dur_ms);
        if (err == 0) {
            tree_why_clear(c, r->cr->uid);             /* content.md 4.4: empty after a success */
            if (!r->plan_only) {
                tree_event_to(c, "moved", rq->src, rq->dst);
                tree_history_push(c, rq->obj_id, rq->src, rq->dst, r->cr->uid);   /* .history */
            }
        } else if (terminal == JOB_REFUSED) {
            tree_event_refused(c, err, rq->src);
        }
    }
    return reply == QUEUE_NO_REPLY ? TREE_MOVE_NOREPLY : err;
}

/* Waits for this job's turn. 0 when it has it and has moved to planning; ECANCELED when its
 * client went away first (nobody is left to move it for). Called with the lock not held. */
static int await_turn(run_t *r, int *waited) {
    tree_ctx_t *c = r->c;
    int err = 0;
    pthread_mutex_lock(&c->lock);
    *waited = !tl_queue_is_next(&c->queue, r->ticket);
    while (!tl_queue_is_next(&c->queue, r->ticket) && !tl_queue_is_orphan(&c->queue, r->ticket)) {
        pthread_cond_wait(&c->cv, &c->lock);
    }
    if (tl_queue_is_orphan(&c->queue, r->ticket)) {
        err = ECANCELED;
    } else if (tl_queue_step(&c->queue, r->ticket, JOB_PLANNING) != 0) {
        err = EIO;
    }
    pthread_mutex_unlock(&c->lock);
    return err;
}

/* One forward step of the job, unless the client has gone: a move not yet started is cancelled
 * then, not run for nobody (flow.md 8.2). 0, or ECANCELED, or EIO for a step out of order. */
static int step_unless_orphan(run_t *r, job_state_e to) {
    tree_ctx_t *c = r->c;
    int err = 0;
    pthread_mutex_lock(&c->lock);
    if (to == JOB_MOVING && tl_queue_is_orphan(&c->queue, r->ticket)) {
        err = ECANCELED;
    } else if (tl_queue_step(&c->queue, r->ticket, to) != 0) {
        err = EIO;
    }
    pthread_mutex_unlock(&c->lock);
    return err;
}

/* The world may have changed mode or been stopped while the job waited: ask again at its turn. */
static int gate_again(run_t *r) {
    tree_ctx_t *c = r->c;
    pthread_mutex_lock(&c->lock);
    uint32_t mode = c->mode;
    pthread_mutex_unlock(&c->lock);
    if (move_gate((int)mode, 0, tree_stop_latched(c) != 0) == MOVE_GATE_RUN) return 0;
    if (tree_stop_latched(c)) {
        why_stopped(c, r->cr->uid);
        return ECANCELED;
    }
    char why[WFS_WHY_LEN];
    if (mode == TREE_MODE_OBSERVE) {
        why_format_observe(why, sizeof why);
    } else {
        /* PLACEHOLDER: no sentence in content.md 4.2 for a mode that went to simulate while a move
         * waited; qnx/referee/why.c should own it. */
        snprintf(why, sizeof why, "The mode is simulate. Nothing moves in simulate mode.\n");
    }
    tree_why_set(c, r->cr->uid, why);
    return EROFS;
}

int tree_move(tree_ctx_t *c, const tl_cred_t *cr, const tree_move_req_t *rq) {
    run_t r;
    memset(&r, 0, sizeof r);
    r.c = c;
    r.cr = cr;
    r.rq = rq;
    uint64_t t0 = tree_now_ns();
    int err = precheck(&r);
    if (err) return finish(&r, JOB_REFUSED, err, t0);

    /* AT-N8: a dry run, and every request in mode simulate, is judged and planned as a dry run
     * (the plan request carries WFS_REQ_F_DRY_RUN, so wfs-plan publishes no trajectory slot) and
     * stops here: no execute request, so no command reaches the arm. */
    pthread_mutex_lock(&c->lock);
    move_gate_e gate = move_gate((int)c->mode, rq->dry_run, tree_stop_latched(c) != 0);
    pthread_mutex_unlock(&c->lock);
    if (gate == MOVE_GATE_REFUSE) {              /* a mode nobody defined: fail closed */
        char why[WFS_WHY_LEN];
        why_format_observe(why, sizeof why);
        tree_why_set(c, cr->uid, why);
        return finish(&r, JOB_REFUSED, EROFS, t0);
    }
    r.plan_only = gate == MOVE_GATE_PLAN_ONLY;
    err = judge(&r, r.plan_only);
    if (err == 0 && r.plan_only) err = plan(&r, 1);
    if (err) return finish(&r, JOB_REFUSED, err, t0);
    if (r.plan_only) {                                                    /* FS-47 stops here */
        char text[128];
        snprintf(text, sizeof text, "would succeed\nduration about %.1f s\n", r.plan.duration_s);
        tree_plan_set(c, cr->uid, text);
        // NOT DRAFTED: in mode simulate the tree should show the world "as if done" (a view
        // overlay, design doc). Today simulate returns the verdict and the plan text and nothing else.
        return finish(&r, JOB_DONE, 0, t0);
    }

    /* Queue: the referee has said yes (nothing moved, nothing published); now wait for the turn. */
    pthread_mutex_lock(&c->lock);
    r.ticket = tl_queue_enter(&c->queue, cr->prio, rq->obj_id, rq->rcvid);
    pthread_mutex_unlock(&c->lock);
    if (r.ticket == 0) {                         /* another caller filled the queue since precheck */
        char why[WFS_WHY_LEN];
        why_format_queue_full(why, sizeof why, WFS_QUEUE_MAX,
                              WFS_QUEUE_MAX);
        tree_why_set(c, cr->uid, why);
        return finish(&r, JOB_REFUSED, EBUSY, t0);
    }
    int waited = 0;
    err = await_turn(&r, &waited);
    if (err == ECANCELED) return finish(&r, JOB_CANCELLED, err, t0);
    if (err) return finish(&r, JOB_REFUSED, err, t0);

    /* Planning: judged again if it waited (FS-116: the world may have changed), then planned. */
    err = gate_again(&r);
    if (err == 0 && waited) err = judge(&r, 0);
    if (err == 0) err = plan(&r, 0);
    if (err == 0) err = step_unless_orphan(&r, JOB_MOVING);
    if (err == ECANCELED) return finish(&r, JOB_CANCELLED, err, t0);   /* the stop, or the client */
    if (err) return finish(&r, JOB_REFUSED, err, t0);

    /* Moving: the arm runs. From here an error is a failure, or a cancel by the stop. */
    err = run_exec(&r);
    if (err) {
        job_state_e end = !r.started ? JOB_REFUSED : (err == ECANCELED ? JOB_CANCELLED : JOB_FAILED);
        return finish(&r, end, err, t0);
    }

    /* Verifying: the camera looks. Only a confirmed move is a success (I-1). */
    err = step_unless_orphan(&r, JOB_VERIFYING);
    if (err == 0) err = verify(&r);
    return finish(&r, err == 0 ? JOB_DONE : JOB_FAILED, err, t0);
}
