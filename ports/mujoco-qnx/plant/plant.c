/* ports/mujoco-qnx/plant/plant.c -- the simulated world as one QNX process (P1-18, prototype).
 *
 * C11 and libmujoco only. It does what host/plant/plant.py does in --lockstep mode, and speaks the
 * same UDP link (technical-doc 6.4, records in qnx/common/ipc.h): it waits for one wfs_arm_cmd_t,
 * advances the model exactly one tick (one mj_step, the scene's own 1 ms timestep), and answers
 * with one wfs_arm_state_t sent to the sender's address at the state port. No clock is read, so a
 * run depends only on its inputs.
 *
 * The physics set-up copies host/plant/plant.py line for line (names, the finger gains, the
 * gripper slew limit, the settle at start-up) so a command sequence gives the same states. Where a
 * number is plant.py's own (not in config.h) it is repeated here with that note; keep them in step.
 *
 * Not done, on purpose: --realtime (wall-clock pacing) and the TCP frame link. Frames need the
 * OpenGL renderer, which the QNX build leaves out (patches/0003), and there is no GL on the target.
 *
 *   wfs-plant --scene FILE [--bind IP] [--cmd-port N] [--state-port N] [--exit-after N]
 *
 * Environment (same names as plant.py): WFS_SCENE, WFS_PLANT_CMD_PORT, WFS_PLANT_STATE_PORT.
 * --exit-after N stops after N replies, state or pose (0 = run until killed); plant.py has no such
 * option, it is for tests. Exit 0 on a clean stop, 1 when the scene or the arm model cannot be
 * loaded.
 *
 * Besides the arm records it answers one more message: a request for a free object's pose
 * (pose_msg.h). It does not step the model.
 */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <mujoco/mujoco.h>

#include "config.h"
#include "ipc.h"
#include "pose_msg.h"

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "the arm records are little-endian on the wire and are copied without conversion"
#endif

#define N WFS_ARM_NJOINTS

/* plant.py's own numbers (not tunables of the QNX side, so not in config.h). */
#define PLANT_GRIP_KP     5000.0   /* N/m per finger */
#define PLANT_GRIP_KD     20.0     /* N*s/m per finger */
#define PLANT_GRIP_V_MAX  0.10     /* m/s per finger: the setpoint slews, the PD law follows */
#define PLANT_PAD_CONDIM  4        /* finger pads: sliding plus torsional friction */
#define PLANT_SETTLE_S    0.3      /* objects drop and settle this long before tick 0 */
static const mjtNum PLANT_PAD_SOLIMP[mjNIMP] = {0.99, 0.999, 0.001, 0.5, 2};

#define PLANT_PORT_CMD    47001
#define PLANT_PORT_STATE  47002
#define PLANT_RECV_TIMEOUT_S 1
#define MODE_NONE 0xFFFFFFFFu

typedef struct {
    mjModel *m;
    mjData *d;
    double dt;
    int qadr[N], dadr[N];       /* arm joints: position and velocity addresses */
    int fqadr[2], fdadr[2];     /* finger joints */
    int act[N + 1];             /* arm actuators, then the gripper's own */
    mjtNum gain[N][mjNGAIN];    /* the model's servo gains, kept to switch modes */
    mjtNum bias[N][mjNBIAS];
    double tau_max[N];
    unsigned char *finger_geom; /* per geom: belongs to a finger */
    unsigned char *free_body;   /* per body: a single free joint, i.e. an object */
    wfs_arm_cmd_t cmd;          /* the command in force */
    uint32_t mode;              /* mode the actuators are set for */
    double gset[2];             /* finger setpoints (slewed) */
    uint32_t tick;
} plant_t;

static double clip(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* ---- set-up ------------------------------------------------------------------------------ */

static int find_id(const mjModel *m, int type, const char *fmt, int i, char *err, int errlen) {
    char name[64];
    snprintf(name, sizeof name, fmt, i);
    int id = mj_name2id(m, type, name);
    if (id < 0) {
        snprintf(err, (size_t)errlen, "model has no %s named '%s'", mju_type2Str(type), name);
    }
    return id;
}

static int lookup_arm(plant_t *p, char *err, int errlen) {
    const mjModel *m = p->m;
    for (int i = 0; i < N; i++) {
        int j = find_id(m, mjOBJ_JOINT, "arm_joint%d", i + 1, err, errlen);
        int a = find_id(m, mjOBJ_ACTUATOR, "arm_actuator%d", i + 1, err, errlen);
        if (j < 0 || a < 0) {
            return -1;
        }
        p->qadr[i] = m->jnt_qposadr[j];
        p->dadr[i] = m->jnt_dofadr[j];
        p->act[i] = a;
        memcpy(p->gain[i], m->actuator_gainprm + (size_t)a * mjNGAIN, sizeof p->gain[i]);
        memcpy(p->bias[i], m->actuator_biasprm + (size_t)a * mjNBIAS, sizeof p->bias[i]);
        p->tau_max[i] = fmax(fabs(m->actuator_forcerange[2 * a]),
                             fabs(m->actuator_forcerange[2 * a + 1]));
    }
    for (int i = 0; i < 2; i++) {
        int j = find_id(m, mjOBJ_JOINT, "arm_finger_joint%d", i + 1, err, errlen);
        if (j < 0) {
            return -1;
        }
        p->fqadr[i] = m->jnt_qposadr[j];
        p->fdadr[i] = m->jnt_dofadr[j];
    }
    p->act[N] = find_id(m, mjOBJ_ACTUATOR, "arm_actuator%d", N + 1, err, errlen);
    return p->act[N] < 0 ? -1 : 0;
}

/* The gripper is driven through qfrc_applied, so its own actuator is neutralised, and the finger
 * pads get stiff contacts, exactly as plant.py's constructor does. */
static int prepare_hand(plant_t *p, char *err, int errlen) {
    mjModel *m = p->m;
    memset(m->actuator_gainprm + (size_t)p->act[N] * mjNGAIN, 0, sizeof(mjtNum) * mjNGAIN);
    memset(m->actuator_biasprm + (size_t)p->act[N] * mjNBIAS, 0, sizeof(mjtNum) * mjNBIAS);
    p->free_body = calloc((size_t)m->nbody, 1);
    p->finger_geom = calloc((size_t)m->ngeom, 1);
    if (p->free_body == NULL || p->finger_geom == NULL) {
        snprintf(err, (size_t)errlen, "out of memory");
        return -1;
    }
    for (int b = 0; b < m->nbody; b++) {
        p->free_body[b] = m->body_jntnum[b] == 1 && m->jnt_type[m->body_jntadr[b]] == mjJNT_FREE;
    }
    int lf = mj_name2id(m, mjOBJ_BODY, "arm_left_finger");
    int rf = mj_name2id(m, mjOBJ_BODY, "arm_right_finger");
    if (lf < 0 || rf < 0) {
        snprintf(err, (size_t)errlen, "model has no arm_left_finger or arm_right_finger body");
        return -1;
    }
    for (int g = 0; g < m->ngeom; g++) {
        if (m->geom_bodyid[g] == lf || m->geom_bodyid[g] == rf) {
            p->finger_geom[g] = 1;
            memcpy(m->geom_solimp + (size_t)g * mjNIMP, PLANT_PAD_SOLIMP, sizeof PLANT_PAD_SOLIMP);
            m->geom_condim[g] = PLANT_PAD_CONDIM;
        }
    }
    return 0;
}

/* Position mode: the model's own servos. Torque mode: servos off (gain and bias zero), the command
 * goes to qfrc_applied. */
static void set_mode(plant_t *p, uint32_t mode) {
    if (mode == p->mode) {
        return;
    }
    for (int i = 0; i < N; i++) {
        mjtNum *g = p->m->actuator_gainprm + (size_t)p->act[i] * mjNGAIN;
        mjtNum *b = p->m->actuator_biasprm + (size_t)p->act[i] * mjNBIAS;
        if (mode == WFS_ARM_MODE_TORQUE) {
            memset(g, 0, sizeof(mjtNum) * mjNGAIN);
            memset(b, 0, sizeof(mjtNum) * mjNBIAS);
        } else {
            memcpy(g, p->gain[i], sizeof p->gain[i]);
            memcpy(b, p->bias[i], sizeof p->bias[i]);
        }
    }
    p->mode = mode;
}

static void step_once(plant_t *p) {
    const wfs_arm_cmd_t *c = &p->cmd;
    mjData *d = p->d;
    for (int i = 0; i < N; i++) {
        if (c->mode == WFS_ARM_MODE_POSITION) {
            d->ctrl[p->act[i]] = c->val[i];
            d->qfrc_applied[p->dadr[i]] = 0;
        } else {
            d->ctrl[p->act[i]] = 0;
            d->qfrc_applied[p->dadr[i]] = clip(c->val[i], -p->tau_max[i], p->tau_max[i]);
        }
    }
    double target = clip(c->grip_target_m, 0.0, WFS_ARM_GRIP_MAX_M) / 2;
    double f_max = c->grip_force_n > 0.0 ? c->grip_force_n : 0.0;
    double slew = PLANT_GRIP_V_MAX * p->dt;
    for (int i = 0; i < 2; i++) {
        p->gset[i] += clip(target - p->gset[i], -slew, slew);
        double f = PLANT_GRIP_KP * (p->gset[i] - d->qpos[p->fqadr[i]]) -
                   PLANT_GRIP_KD * d->qvel[p->fdadr[i]];
        d->qfrc_applied[p->fdadr[i]] = clip(f, -f_max, f_max);
    }
    mj_step(p->m, d);
}

/* Back to the start: arm at the park pose, gripper open, objects dropped and settled. */
static void plant_reset(plant_t *p) {
    mjModel *m = p->m;
    mjData *d = p->d;
    mj_resetData(m, d);
    for (int i = 0; i < N; i++) {
        d->qpos[p->qadr[i]] = WFS_ARM_PARK_Q[i];
    }
    for (int i = 0; i < 2; i++) {
        d->qpos[p->fqadr[i]] = WFS_ARM_GRIP_MAX_M / 2;
        p->gset[i] = d->qpos[p->fqadr[i]];
    }
    p->mode = MODE_NONE;
    set_mode(p, WFS_ARM_MODE_POSITION);
    memset(&p->cmd, 0, sizeof p->cmd);
    p->cmd.mode = WFS_ARM_MODE_POSITION;
    memcpy(p->cmd.val, WFS_ARM_PARK_Q, sizeof p->cmd.val);
    p->cmd.grip_target_m = WFS_ARM_GRIP_MAX_M;
    p->cmd.grip_force_n = WFS_ARM_GRIP_FORCE_N;
    mj_forward(m, d);
    long settle = lround(PLANT_SETTLE_S / p->dt);
    for (long i = 0; i < settle; i++) {
        step_once(p);
    }
    d->time = 0.0;
    p->tick = 0;
}

static int plant_open(plant_t *p, const char *scene, char *err, int errlen) {
    memset(p, 0, sizeof *p);
    p->m = mj_loadXML(scene, NULL, err, errlen);
    if (p->m == NULL) {
        return -1;
    }
    p->d = mj_makeData(p->m);
    if (p->d == NULL) {
        snprintf(err, (size_t)errlen, "mj_makeData failed");
        return -1;
    }
    p->dt = p->m->opt.timestep;
    if (lookup_arm(p, err, errlen) != 0 || prepare_hand(p, err, errlen) != 0) {
        return -1;
    }
    plant_reset(p);
    return 0;
}

/* ---- state -------------------------------------------------------------------------------- */

/* True while a finger touches a free object (an object, not the arm or a place). */
static int gripping(const plant_t *p) {
    const mjModel *m = p->m;
    for (int i = 0; i < p->d->ncon; i++) {
        const mjContact *c = &p->d->contact[i];
        int a = p->finger_geom[c->geom1], b = p->finger_geom[c->geom2];
        if (a != b && p->free_body[m->geom_bodyid[a ? c->geom2 : c->geom1]]) {
            return 1;
        }
    }
    return 0;
}

static void plant_state(const plant_t *p, uint32_t req_id, wfs_arm_state_t *s) {
    const mjData *d = p->d;
    memset(s, 0, sizeof *s);
    wfs_hdr_init(&s->hdr, WFS_MSG_ARM_STATE, req_id);
    s->tick = p->tick;
    s->flags = WFS_ARM_F_ENABLED | (gripping(p) ? WFS_ARM_F_GRIP_CONTACT : 0u);
    for (int i = 0; i < N; i++) {
        s->q[i] = d->qpos[p->qadr[i]];
        s->qd[i] = d->qvel[p->dadr[i]];
        s->tau[i] = d->qfrc_actuator[p->dadr[i]] + d->qfrc_applied[p->dadr[i]];
    }
    s->grip_m = d->qpos[p->fqadr[0]] + d->qpos[p->fqadr[1]];
}

/* ---- the link ----------------------------------------------------------------------------- */

/* Anything a peer must not be trusted to send is refused, as ArmCmd.unpack does. */
static int cmd_parse(const void *buf, ssize_t n, wfs_arm_cmd_t *c) {
    if (n != (ssize_t)sizeof *c) {
        return 0;
    }
    memcpy(c, buf, sizeof *c);
    if (!wfs_hdr_ok(&c->hdr, WFS_MSG_ARM_CMD) ||
        (c->mode != WFS_ARM_MODE_TORQUE && c->mode != WFS_ARM_MODE_POSITION)) {
        return 0;
    }
    for (int i = 0; i < N; i++) {
        if (!isfinite(c->val[i])) {
            return 0;
        }
    }
    return isfinite(c->grip_target_m) && isfinite(c->grip_force_n);
}

static int pose_parse(const void *buf, ssize_t n, wfs_pose_req_t *q) {
    if (n != (ssize_t)sizeof *q) {
        return 0;
    }
    memcpy(q, buf, sizeof *q);
    return wfs_hdr_ok(&q->hdr, WFS_MSG_POSE_REQ);
}

/* The name comes off the network: it must end inside the field before it is looked up. */
static void pose_answer(const plant_t *p, const wfs_pose_req_t *q, wfs_pose_reply_t *r) {
    memset(r, 0, sizeof *r);
    wfs_hdr_init(&r->hdr, WFS_MSG_POSE_REQ | WFS_MSG_REPLY_BIT, q->hdr.req_id);
    r->tick = p->tick;
    r->err = EINVAL;
    if (memchr(q->name, '\0', sizeof q->name) == NULL) {
        return;
    }
    r->err = ENOENT;
    int b = mj_name2id(p->m, mjOBJ_BODY, q->name);
    if (b < 0 || !p->free_body[b]) {
        return;
    }
    const mjtNum *x = p->d->qpos + p->m->jnt_qposadr[p->m->body_jntadr[b]];
    for (int i = 0; i < 3; i++) {
        r->pos[i] = x[i];
    }
    for (int i = 0; i < 4; i++) {
        r->quat[i] = x[3 + i];
    }
    r->err = 0;
}

static int link_open(const char *ip, int port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in sa;
    struct timeval tv = {PLANT_RECV_TIMEOUT_S, 0};
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (fd < 0 || inet_pton(AF_INET, ip, &sa.sin_addr) != 1 ||
        bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0 ||
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) != 0) {
        perror("plant: command socket");
        return -1;
    }
    return fd;
}

typedef struct {
    const char *scene;
    const char *bind_ip;
    int cmd_port, state_port;
    long exit_after;
} opts_t;

static long env_long(const char *name, long dflt) {
    const char *v = getenv(name);
    return v != NULL && *v != '\0' ? strtol(v, NULL, 10) : dflt;
}

static int parse_args(int argc, char **argv, opts_t *o) {
    o->scene = getenv("WFS_SCENE");
    o->bind_ip = "127.0.0.1";
    o->cmd_port = (int)env_long("WFS_PLANT_CMD_PORT", PLANT_PORT_CMD);
    o->state_port = (int)env_long("WFS_PLANT_STATE_PORT", PLANT_PORT_STATE);
    o->exit_after = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(a, "--lockstep") == 0) {
            continue;   /* the only mode there is; accepted so plant.py's command line works */
        } else if (v == NULL) {
            return -1;
        } else if (strcmp(a, "--scene") == 0) {
            o->scene = v;
        } else if (strcmp(a, "--bind") == 0) {
            o->bind_ip = v;
        } else if (strcmp(a, "--cmd-port") == 0) {
            o->cmd_port = atoi(v);
        } else if (strcmp(a, "--state-port") == 0) {
            o->state_port = atoi(v);
        } else if (strcmp(a, "--exit-after") == 0) {
            o->exit_after = atol(v);
        } else {
            return -1;
        }
        i++;
    }
    return o->scene != NULL ? 0 : -1;
}

/* The reply goes to the sender's IP at the fixed state port, not to the sender's own port. */
static void reply_to(int fd, struct sockaddr_in *peer, int state_port, const void *msg,
                     size_t len) {
    peer->sin_port = htons((uint16_t)state_port);
    if (sendto(fd, msg, len, 0, (struct sockaddr *)peer, sizeof *peer) < 0) {
        perror("plant: sendto");
    }
}

/* One tick per valid command; a pose request is answered without a tick. Returns the number of
 * replies sent. */
static long serve(plant_t *p, int fd, const opts_t *o, long *bad) {
    struct sockaddr_in peer;
    long replies = 0;
    while (o->exit_after == 0 || replies < o->exit_after) {
        unsigned char buf[2048];
        socklen_t plen = sizeof peer;
        wfs_arm_cmd_t c;
        wfs_pose_req_t q;
        ssize_t n = recvfrom(fd, buf, sizeof buf, 0, (struct sockaddr *)&peer, &plen);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                continue;   /* nothing within the timeout: keep waiting */
            }
            perror("plant: recvfrom");
            break;
        }
        if (cmd_parse(buf, n, &c)) {
            set_mode(p, c.mode);
            p->cmd = c;
            step_once(p);
            p->tick++;
            wfs_arm_state_t s;
            plant_state(p, c.hdr.req_id, &s);
            reply_to(fd, &peer, o->state_port, &s, sizeof s);
        } else if (pose_parse(buf, n, &q)) {
            wfs_pose_reply_t r;
            pose_answer(p, &q, &r);
            reply_to(fd, &peer, o->state_port, &r, sizeof r);
        } else {
            (*bad)++;
            continue;
        }
        replies++;
    }
    return replies;
}

int main(int argc, char **argv) {
    opts_t o;
    plant_t p;
    char err[1024] = "";
    if (parse_args(argc, argv, &o) != 0) {
        fprintf(stderr, "usage: %s --scene FILE [--bind IP] [--cmd-port N] [--state-port N] "
                        "[--exit-after N]\n", argv[0]);
        return 2;
    }
    if (plant_open(&p, o.scene, err, (int)sizeof err) != 0) {
        fprintf(stderr, "plant: %s\n", err);
        return 1;
    }
    int fd = link_open(o.bind_ip, o.cmd_port);
    if (fd < 0) {
        return 1;
    }
    fprintf(stderr, "plant: %s, lockstep, udp cmd %s:%d -> state port %d, frames off\n", o.scene,
            o.bind_ip, o.cmd_port, o.state_port);
    long bad = 0;
    long replies = serve(&p, fd, &o, &bad);
    fprintf(stderr, "plant: %ld replies, %ld bad datagrams\n", replies, bad);
    mj_deleteData(p.d);
    mj_deleteModel(p.m);
    return 0;
}
