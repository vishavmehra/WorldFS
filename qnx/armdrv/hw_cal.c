/* qnx/armdrv/hw_cal.c -- servo profile, per-joint calibration and unit conversion (pure).
 * See hw_cal.h. */
#include "hw_cal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "conf.h"

const char *hw_err_name(int err) {
    switch (err) {
    case HW_OK:          return "ok";
    case HW_E_ARG:       return "bad argument or message header";
    case HW_E_MODE:      return "only position mode is supported";
    case HW_E_NONFINITE: return "not a finite number";
    case HW_E_RANGE:     return "outside the calibrated range";
    case HW_E_IO:        return "serial read or write failed";
    case HW_E_NOSERVO:   return "a servo did not answer its ping";
    case HW_E_REPLY:     return "bad reply from a servo";
    case HW_E_CAL:       return "calibration file is incomplete or inconsistent";
    case HW_E_STATE:     return "bus not started, or dead";
    case HW_E_FAULT:     return "a servo reports an error";
    case HW_E_LINK:      return "a servo did not answer this cycle";
    case HW_E_TIMEOUT:   return "timeout";
    default:             return "unknown error";
    }
}

/* ---- defaults ------------------------------------------------------------------------- */

void hw_cal_defaults(hw_cal_set_t *c) {
    memset(c, 0, sizeof *c);
    /* PROPOSED DECISION: the register map of the smart-servo family the SO-ARM100 uses.
     * VERIFY ON HARDWARE against the servo datasheet before the first torque-on. */
    c->prof.big_endian = 0;
    c->prof.ack_writes = 1;
    c->prof.echo_tx = 0;
    c->prof.reg_torque_enable = 40;
    c->prof.reg_accel = 41;
    c->prof.reg_goal_pos = 42;
    c->prof.reg_goal_speed = 46;
    c->prof.reg_torque_limit = 48;
    c->prof.reg_present = 56;
    c->prof.speed_sign_bit = 15;
    c->prof.load_sign_bit = 10;
    c->prof.raw_full = WFS_HW_RAW_FULL;
    c->prof.torque_full = WFS_HW_TORQUE_FULL_RAW;
    c->grip_force_full_n = WFS_HW_GRIP_FORCE_FULL_N;
}

/* ---- loader --------------------------------------------------------------------------- */

/* ---- the bounded string builder (declared in hw_cal.h) --------------------------------- */

void hw_sb_init(hw_sb_t *s, char *p, size_t cap) {
    s->p = p;
    s->cap = cap;
    s->n = 0;
    if (p != NULL && cap > 0) p[0] = '\0';
}

void hw_sb_add_n(hw_sb_t *s, const char *t, size_t k) {
    if (s->p == NULL || s->cap == 0 || t == NULL) return;
    size_t room = s->cap - s->n - 1;
    if (k > room) k = room;
    memcpy(s->p + s->n, t, k);
    s->n += k;
    s->p[s->n] = '\0';
}

void hw_sb_add(hw_sb_t *s, const char *t) {
    if (t != NULL) hw_sb_add_n(s, t, strlen(t));
}

void hw_sb_add_int(hw_sb_t *s, long v) {
    char tmp[24];                  /* 20 digits of a 64-bit value, a sign and the end mark */
    size_t i = sizeof tmp - 1;
    unsigned long u = v < 0 ? 0ul - (unsigned long)v : (unsigned long)v;
    tmp[i] = '\0';
    do {
        tmp[--i] = (char)('0' + u % 10ul);
        u /= 10ul;
    } while (u != 0ul && i > 1);
    if (v < 0) tmp[--i] = '-';
    hw_sb_add(s, tmp + i);
}

/* A reason text: fmt with each "%s" replaced by the next of a, b. Nothing else is expanded. */
static int bad(char *why, size_t why_sz, const char *fmt, const char *a, const char *b) {
    if (why != NULL && why_sz > 0) {
        hw_sb_t s;
        const char *arg[2] = { a, b };
        int k = 0;
        hw_sb_init(&s, why, why_sz);
        while (*fmt != '\0') {
            const char *mark = strstr(fmt, "%s");
            if (mark == NULL) {
                hw_sb_add(&s, fmt);
                break;
            }
            hw_sb_add_n(&s, fmt, (size_t)(mark - fmt));
            if (k < 2) hw_sb_add(&s, arg[k++]);
            fmt = mark + 2;
        }
    }
    return HW_E_CAL;
}

/* "<head>grip" or "<head>j<i>": the channel's label in calibration keys and in reasons. */
static void chan_label(char *out, size_t sz, const char *head, int i) {
    hw_sb_t s;
    hw_sb_init(&s, out, sz);
    hw_sb_add(&s, head);
    if (i == HW_CH_GRIP) {
        hw_sb_add(&s, "grip");
    } else {
        hw_sb_add(&s, "j");
        hw_sb_add_int(&s, (long)i);
    }
}

/* "<prefix>.<name>" in the caller's buffer. */
static const char *chan_key(char *key, size_t sz, const char *prefix, const char *name) {
    hw_sb_t s;
    hw_sb_init(&s, key, sz);
    hw_sb_add(&s, prefix);
    hw_sb_add(&s, ".");
    hw_sb_add(&s, name);
    return key;
}

/* An integer key that may be absent (*v keeps its default) but must be a whole number in
 * [lo, hi] when present. */
static int opt_int(const char *t, size_t n, const char *key, long lo, long hi, long *v,
                   char *why, size_t why_sz) {
    long x;
    int r = conf_get_int(t, n, key, &x);
    if (r == CONF_NOKEY) return HW_OK;
    if (r != CONF_OK || x < lo || x > hi) return bad(why, why_sz, "%s is not a whole number %s",
                                                     key, "in its range");
    *v = x;
    return HW_OK;
}

static int req_int(const char *t, size_t n, const char *key, long lo, long hi, long *v,
                   char *why, size_t why_sz) {
    long x;
    if (conf_get_int(t, n, key, &x) == CONF_NOKEY) {
        return bad(why, why_sz, "%s is missing%s", key, "");
    }
    return opt_int(t, n, key, lo, hi, v, why, why_sz);
}

static int req_dbl(const char *t, size_t n, const char *key, double *v, char *why,
                   size_t why_sz) {
    char buf[48];
    char *end = NULL;
    int r = conf_get(t, n, key, buf, sizeof buf);
    if (r == CONF_NOKEY) return bad(why, why_sz, "%s is missing%s", key, "");
    double x = (r == CONF_OK) ? strtod(buf, &end) : 0.0;
    if (r != CONF_OK || end == buf || *end != '\0' || !isfinite(x)) {
        return bad(why, why_sz, "%s is not a finite number%s", key, "");
    }
    *v = x;
    return HW_OK;
}

static int load_chan(hw_chan_cal_t *ch, const char *prefix, const char *t, size_t n, char *why,
                     size_t why_sz) {
    char key[40];
    long v = 0;
    int r;
#define KEY(name) chan_key(key, sizeof key, prefix, name)
    if ((r = req_int(t, n, KEY("id"), 1, HW_ID_MAX, &v, why, why_sz)) != 0) return r;
    ch->id = (uint8_t)v;
    if ((r = req_int(t, n, KEY("dir"), -1, 1, &v, why, why_sz)) != 0) return r;
    ch->dir = (int8_t)v;
    if ((r = req_int(t, n, KEY("zero"), -1000000, 1000000, &v, why, why_sz)) != 0) return r;
    ch->zero_raw = (int32_t)v;
    if ((r = req_dbl(t, n, KEY("scale"), &ch->raw_per_unit, why, why_sz)) != 0) return r;
    if ((r = req_int(t, n, KEY("min"), 0, 65535, &v, why, why_sz)) != 0) return r;
    ch->raw_min = (int32_t)v;
    if ((r = req_int(t, n, KEY("max"), 0, 65535, &v, why, why_sz)) != 0) return r;
    ch->raw_max = (int32_t)v;
#undef KEY
    return HW_OK;
}

#define PINT(type, field, key, lo, hi) do { \
        long v_ = (long)c->prof.field; \
        if ((r = opt_int(text, len, key, lo, hi, &v_, why, why_sz)) != 0) return r; \
        c->prof.field = (type)v_; } while (0)

static int load_profile(hw_cal_set_t *c, const char *text, size_t len, char *why, size_t why_sz) {
    int r;
    PINT(uint8_t, big_endian, "hw.big_endian", 0, 1);
    PINT(uint8_t, ack_writes, "hw.ack_writes", 0, 1);
    PINT(uint8_t, echo_tx, "hw.echo_tx", 0, 1);
    PINT(uint8_t, reg_torque_enable, "hw.reg.torque_enable", 1, 250);
    PINT(uint8_t, reg_accel, "hw.reg.accel", 0, 250);
    PINT(uint8_t, reg_goal_pos, "hw.reg.goal_pos", 1, 250);
    PINT(uint8_t, reg_goal_speed, "hw.reg.goal_speed", 0, 250);
    PINT(uint8_t, reg_torque_limit, "hw.reg.torque_limit", 0, 250);
    PINT(uint8_t, reg_present, "hw.reg.present", 1, 240);
    PINT(uint8_t, speed_sign_bit, "hw.speed_sign_bit", 0, 15);
    PINT(uint8_t, load_sign_bit, "hw.load_sign_bit", 0, 15);
    PINT(uint16_t, raw_full, "hw.raw_full", 255, 65535);
    PINT(uint16_t, torque_full, "hw.torque_full", 1, 65535);
    return HW_OK;
}

int hw_cal_load(hw_cal_set_t *c, const char *text, size_t len, char *why, size_t why_sz) {
    char prefix[16];
    if (why != NULL && why_sz > 0) why[0] = '\0';
    if (c == NULL || text == NULL) return bad(why, why_sz, "no calibration text%s%s", "", "");
    hw_cal_defaults(c);
    int r = load_profile(c, text, len, why, why_sz);
    if (r != HW_OK) return r;
    for (int i = 0; i < HW_NCH; i++) {
        chan_label(prefix, sizeof prefix, "hw.", i);
        if ((r = load_chan(&c->ch[i], prefix, text, len, why, why_sz)) != HW_OK) return r;
    }
    char buf[48];
    if (conf_get(text, len, "hw.grip.force_full_n", buf, sizeof buf) == CONF_OK) {
        r = req_dbl(text, len, "hw.grip.force_full_n", &c->grip_force_full_n, why, why_sz);
        if (r != HW_OK) return r;
    }
    return hw_cal_validate(c, why, why_sz);
}

int hw_cal_validate(const hw_cal_set_t *c, char *why, size_t why_sz) {
    char name[16];
    const hw_profile_t *p = &c->prof;
    if (p->reg_torque_enable == 0 || p->reg_goal_pos == 0 || p->reg_present == 0) {
        return bad(why, why_sz, "the servo profile has no %s%s", "register address", "");
    }
    if (!(c->grip_force_full_n > 0.0) || !isfinite(c->grip_force_full_n)) {
        return bad(why, why_sz, "hw.grip.force_full_n must be above 0%s%s", "", "");
    }
    for (int i = 0; i < HW_NCH; i++) {
        const hw_chan_cal_t *a = &c->ch[i];
        chan_label(name, sizeof name, "", i);
        if (a->id < 1 || a->id > HW_ID_MAX || (a->dir != 1 && a->dir != -1)) {
            return bad(why, why_sz, "%s: id must be 1..253 and dir +1 or -1%s", name, "");
        }
        if (!(a->raw_per_unit > 0.0) || !isfinite(a->raw_per_unit)) {
            return bad(why, why_sz, "%s: scale must be a number above 0%s", name, "");
        }
        if (a->raw_min < 0 || a->raw_min >= a->raw_max || a->raw_max > (int32_t)p->raw_full) {
            return bad(why, why_sz, "%s: need 0 <= min < max <= raw_full%s", name, "");
        }
        for (int k = 0; k < i; k++) {
            if (c->ch[k].id == a->id) {
                return bad(why, why_sz, "%s: servo id used twice%s", name, "");
            }
        }
    }
    return HW_OK;
}

/* ---- conversion ----------------------------------------------------------------------- */

int hw_cal_to_raw(const hw_chan_cal_t *ch, double x, int32_t *raw) {
    if (!isfinite(x)) return HW_E_NONFINITE;
    double r = (double)ch->zero_raw + (double)ch->dir * x * ch->raw_per_unit;
    if (!(r > -1e9 && r < 1e9)) return HW_E_RANGE;          /* also catches a NaN from inf * 0 */
    int32_t v = (int32_t)floor(r + 0.5);
    if (v < ch->raw_min || v > ch->raw_max) return HW_E_RANGE;
    *raw = v;
    return HW_OK;
}

double hw_cal_from_raw(const hw_chan_cal_t *ch, int32_t raw) {
    return (double)ch->dir * ((double)raw - (double)ch->zero_raw) / ch->raw_per_unit;
}

double hw_cal_speed_from_raw(const hw_chan_cal_t *ch, int32_t raw_speed) {
    return (double)ch->dir * (double)raw_speed / ch->raw_per_unit;
}

int hw_cal_cmd_to_raw(const hw_cal_set_t *c, const wfs_arm_cmd_t *cmd, int32_t raw[HW_NCH],
                      uint16_t *torque_limit_raw) {
    int32_t tmp[HW_NCH];
    if (c == NULL || cmd == NULL || raw == NULL || torque_limit_raw == NULL) return HW_E_ARG;
    if (!wfs_hdr_ok(&cmd->hdr, WFS_MSG_ARM_CMD)) return HW_E_ARG;
    if (cmd->mode != WFS_ARM_MODE_POSITION) return HW_E_MODE;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        int r = hw_cal_to_raw(&c->ch[j], cmd->val[j], &tmp[j]);
        if (r != HW_OK) return r;
    }
    int r = hw_cal_to_raw(&c->ch[HW_CH_GRIP], cmd->grip_target_m, &tmp[HW_CH_GRIP]);
    if (r != HW_OK) return r;
    if (!isfinite(cmd->grip_force_n) || cmd->grip_force_n < 0.0) return HW_E_NONFINITE;
    double frac = cmd->grip_force_n / c->grip_force_full_n;
    if (frac > 1.0) frac = 1.0;
    memcpy(raw, tmp, sizeof tmp);
    *torque_limit_raw = (uint16_t)floor(frac * (double)c->prof.torque_full + 0.5);
    return HW_OK;
}
