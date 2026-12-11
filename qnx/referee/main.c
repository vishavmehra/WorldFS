/* qnx/referee/main.c -- wfs-referee: receive loop. Built with qcc, not run on QNX yet.
 *
 * Start-up order step 5 (technical-doc 7.3). Answers JUDGE_REQ and RULES_RELOAD from wfs-tree, and
 * keeps the table of doors and switches that wfs-tree forwards from the plant (ACTUATE_STATE).
 * It is a pure function of (scene snapshot, request, rules): it moves nothing and writes nothing
 * outside its own memory (architecture 6.1). Single-threaded; each reply is sent exactly once.
 *
 * Usage: wfs-referee [--rules <file>] [--quota <kg per hour>] [--quota-user <uid>=<kg per hour>]
 *
 * The quota (P1-12, check 16) is off unless --quota or --quota-user is given. The ledger is the
 * one piece of state this process keeps; it is charged here, after a real (not dry-run) move is
 * approved, and a restart of the referee starts a new hour.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prio.h"
#include "actuate_msg.h"
#include "checks.h"
#include "placement.h"
#include "quota.h"
#include "rules.h"
#include "why.h"
#include "scene_reader.h"
#include "srv_glue.h"

#define WFS_REFEREE_RULES_FILE_DEFAULT "/var/worldfs/rules" /* CONFIG-REQUEST: env.template 4.1 */

/* Large enough for the rules text a reload carries after its header. */
typedef union {
    wfs_srv_head_t head;
    wfs_msg_judge_req_t judge;
    wfs_msg_actuate_state_t actuate;
    struct {
        wfs_msg_rules_reload_req_t hdr;
        char text[WFS_RULES_MAX_BYTES];
    } reload;
} referee_msg_t;

static referee_msg_t msg;                       /* 16 KB: static, not on the stack */
static wfs_scene_t snap;                        /* 22 KB snapshot, same reason */
static wfs_scene_reader_t reader;
static wfs_rules_t rules;                       /* the table every judgement uses */
static wfs_rules_t fresh;                       /* a reload is parsed here, then copied */
static placement_grid_t grid;                   /* work space of the placement search */
static quota_ledger_t ledger;                   /* kilograms moved per hour per user (P1-12) */
static wfs_actuators_t acts;                    /* the plant's doors and switches; all zero = none */

/* ---- JUDGE_REQ --------------------------------------------------------------------------- */

static void on_judge(int rcvid, const wfs_msg_judge_req_t *req) {
    wfs_msg_judge_reply_t rep;
    memset(&rep, 0, sizeof rep);
    wfs_hdr_init(&rep.hdr, WFS_MSG_JUDGE_REQ | WFS_MSG_REPLY_BIT, req->hdr.req_id);
    if (req->ngroups > WFS_IPC_MAX_GROUPS) {
        rep.err = EINVAL;                       /* a count that would walk off the array */
    } else if (wfs_scene_reader_snapshot(&reader, &snap) != 0) {
        rep.err = EIO;                          /* unhealthy scene: do not judge on old data */
        snprintf(rep.why, sizeof rep.why, "the scene block cannot be read");
    } else {
        /* wfs-tree sends the pid of the process that asked, so the holder of a flock() passes
         * check 5; gid names are not looked up (NULL). */
        referee_request_t rq;
        memset(&rq, 0, sizeof rq);
        rq.msg = *req;
        rq.caller_pid = req->caller_pid;
        rq.world.act = (req->flags & WFS_REQ_F_ACT) != 0;
        rq.world.stopped = (req->flags & WFS_REQ_F_STOPPED) != 0;
        rq.world.hand_present = (req->flags & WFS_REQ_F_HAND_PRESENT) != 0;
        rq.world.busy = (req->flags & WFS_REQ_F_BUSY) != 0;
        rq.world.active_job_id = req->active_job_id;
        memcpy(rq.world.estop_time, req->estop_time, sizeof rq.world.estop_time);
        rq.world.estop_time[sizeof rq.world.estop_time - 1] = '\0';
        referee_verdict_t v;
        memset(&v, 0, sizeof v);
        uint64_t now_ns = wfs_mono_ns();
        rq.quota = &ledger;
        rq.quota_look = quota_check;
        actuate_judge_move(&snap, &rq, now_ns, &rules, &grid, &acts, &v);
        /* Charge the hour when a real move is approved; a dry run and a what-if never do. The
         * ledger is only asked to remember a new user here, so a full ledger refuses here. */
        if (v.err == 0 && !(req->flags & WFS_REQ_F_DRY_RUN)) {
            quota_verdict_t qv;
            if (quota_charge(&ledger, req->uid, v.carried_kg, now_ns / 1000000000ull, &qv) != 0) {
                v.err = wfs_check_errno(WFS_CHECK_QUOTA);
                v.check_id = WFS_CHECK_QUOTA;
                snprintf(v.check, sizeof v.check, "%s", wfs_check_name(WFS_CHECK_QUOTA));
                quota_format_why(v.why, sizeof v.why, "this user", "the object", &qv);
            }
        }
        rep.err = v.err;
        rep.rule_line = v.rule_line;
        memcpy(rep.check, v.check, sizeof rep.check);
        rep.placement = v.placement;
        rep.speed_frac = v.speed_frac;
        memcpy(rep.why, v.why, sizeof rep.why);
    }
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreply.html): MsgReply(rcvid, status, msg, size) replies exactly once (I-10)
    MsgReply(rcvid, EOK, &rep, sizeof rep);
}

/* ---- ACTUATE_STATE ----------------------------------------------------------------------- */

/* The plant's last word on its doors and switches, forwarded by wfs-tree (props_actuate.h). A
 * table that fails actuate_table_check is refused and the old one stands. */
static void on_actuate_state(int rcvid, const struct _msg_info *info) {
    int err = 0;
    if ((size_t)info->msglen != sizeof msg.actuate) {
        err = EMSGSIZE;
    } else {
        err = actuate_table_check(&msg.actuate.acts);
        if (err == 0) {
            acts = msg.actuate.acts;
        }
    }
    wfs_srv_reply_status(rcvid, WFS_MSG_ACTUATE_STATE, msg.actuate.hdr.req_id, err);
}

/* ---- RULES_RELOAD ------------------------------------------------------------------------ */

static void on_reload(int rcvid, const struct _msg_info *info) {
    wfs_msg_rules_reload_reply_t rep;
    memset(&rep, 0, sizeof rep);
    wfs_hdr_init(&rep.hdr, WFS_MSG_RULES_RELOAD | WFS_MSG_REPLY_BIT, msg.reload.hdr.hdr.req_id);
    uint32_t len = msg.reload.hdr.text_len;
    size_t want = sizeof msg.reload.hdr + (size_t)len;
    // QNX 8.0 headers: _msg_info sys/neutrino.h:188; srcmsglen sys/neutrino.h:163 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/_msg_info.html] struct _msg_info .srcmsglen is the size the client sent, .msglen what
    // arrived
    if (len > WFS_RULES_MAX_BYTES || (size_t)info->srcmsglen != want ||
        (size_t)info->msglen != want) {
        rep.err = EMSGSIZE;                     /* header says more than was sent, or too much */
    } else {
        /* A bad reload keeps the old table (rules.h); only a good one replaces it. */
        wfs_rules_error_t perr;
        if (rules_parse(msg.reload.text, len, &fresh, &perr) == 0) {
            rules = fresh;
            rep.n_rules = rules.n;
        } else {
            rep.err = EINVAL;
            rep.error_line = perr.line;
        }
    }
    MsgReply(rcvid, EOK, &rep, sizeof rep);
}

/* ---- start-up and loop ------------------------------------------------------------------- */

/* Boot (rules.h): the table is fail-closed. A file that is missing, unreadable, too big or not
 * valid leaves a table that refuses every move with a sentence naming the file, the line and the
 * reason, so a mistyped rule never opens the arm; the same sentence is logged here. */
static void load_rules_file(const char *path) {
    static char text[WFS_RULES_MAX_BYTES + 1];
    FILE *f = fopen(path, "r");
    size_t n = 0;
    int ok = f != NULL;
    if (ok) {
        n = fread(text, 1, sizeof text, f);
        ok = !ferror(f) && n <= WFS_RULES_MAX_BYTES;
        fclose(f);
    }
    if (ok && rules_load(path, text, n, &rules) == 0) return;
    if (!ok) rules_load_unreadable(path, &rules);
    char why[WFS_WHY_LEN];
    why_format_rules_failed(why, sizeof why, rules.fail_file, rules.fail_line,
                            rules_error_text(rules.fail_code));
    fprintf(stderr, "wfs-referee: %s\n", why);
}

static void serve(name_attach_t *att) {
    for (;;) {
        struct _msg_info info;
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/_msg_info.html): MsgReceive(chid, msg, bytes, &info) fills info.msglen and
        // info.srcmsglen
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, &info);
        if (rcvid == -1) continue;
        if (wfs_srv_common(rcvid, &msg.head)) continue;
        if (rcvid == 0) continue;               /* no pulse is expected here */
        uint16_t type = msg.head.hdr.type;
        if (msg.head.hdr.version != WFS_IPC_VERSION) {
            wfs_srv_reply_status(rcvid, type, msg.head.hdr.req_id, EPROTO);
        } else if (type == WFS_MSG_JUDGE_REQ && (size_t)info.msglen >= sizeof msg.judge) {
            on_judge(rcvid, &msg.judge);
        } else if (type == WFS_MSG_ACTUATE_STATE) {
            on_actuate_state(rcvid, &info);
        } else if (type == WFS_MSG_RULES_RELOAD &&
                   (size_t)info.msglen >= sizeof msg.reload.hdr) {
            on_reload(rcvid, &info);
        } else {
            // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgerror.html): MsgError(rcvid, errno) makes the client's MsgSend fail with it
            MsgError(rcvid, type == WFS_MSG_JUDGE_REQ ? EMSGSIZE : ENOSYS);
        }
    }
}

/* "<uid>=<kg per hour>" for --quota-user; false on anything else. */
static int parse_user_quota(const char *s, uint32_t *uid, double *kg) {
    char *end = NULL;
    unsigned long u = strtoul(s, &end, 10);
    if (end == s || *end != '=' || u > UINT32_MAX) return 0;
    const char *num = end + 1;
    *kg = strtod(num, &end);
    *uid = (uint32_t)u;
    return end != num && *end == '\0';
}

int main(int argc, char **argv) {
    const char *rules_path = WFS_REFEREE_RULES_FILE_DEFAULT;
    static const char usage[] = "usage: wfs-referee [--rules <file>] [--quota <kg per hour>] "
                                "[--quota-user <uid>=<kg per hour>]\n";
    quota_init(&ledger, 0.0);
    for (int i = 1; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "--rules") == 0) {
            rules_path = argv[i + 1];
        } else if (strcmp(argv[i], "--quota") == 0) {
            char *end = NULL;
            double kg = strtod(argv[i + 1], &end);
            if (end == argv[i + 1] || *end != '\0' || !(kg >= 0.0)) {
                fputs(usage, stderr);
                return EXIT_FAILURE;
            }
            ledger.default_kg = kg;               /* quota_init here would erase --quota-user */
        } else if (strcmp(argv[i], "--quota-user") == 0) {
            uint32_t uid;
            double kg;
            if (!parse_user_quota(argv[i + 1], &uid, &kg) ||
                quota_set_limit(&ledger, uid, kg) != 0) {
                fputs(usage, stderr);
                return EXIT_FAILURE;
            }
        } else {
            fputs(usage, stderr);
            return EXIT_FAILURE;
        }
    }
    load_rules_file(rules_path);
    if (wfs_scene_reader_open(&reader, "wfs-referee", WFS_SRV_CONNECT_TRIES) != 0) {
        return EXIT_FAILURE;
    }
    name_attach_t *att = wfs_srv_attach(WFS_NAME_REFEREE);
    if (att == NULL) {
        fprintf(stderr, "wfs-referee: cannot register %s\n", WFS_NAME_REFEREE);
        return EXIT_FAILURE;
    }
    wfs_srv_set_prio(WFS_PRIO_REFEREE);
    serve(att);
    return EXIT_FAILURE;
}
