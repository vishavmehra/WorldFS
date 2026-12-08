/* qnx/tree/control_logic.c -- the .wfs control files (pure; see control_logic.h). */
#include "control_logic.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define WORD_MAX 32                               /* longest write to mode or estop */
#define LINE_MAX_BYTES (2 * WFS_CTL_PATH_MAX + 8)  /* longest plan command line */

static const char *const mode_word[CMODE_COUNT] = { "observe", "simulate", "act" };

/* Who may write which file (filesystem-spec section 6, "Who may write"). */
typedef enum { W_NONE, W_OPERATOR, W_ANYONE, W_ESTOP } writer_e;

static writer_e writer_of(res_ctl_e ctl) {
    switch (ctl) {
    case CTL_MODE:
    case CTL_RULES: return W_OPERATOR;
    case CTL_PLAN:  return W_ANYONE;   /* the permissions the command would need: the glue's job */
    case CTL_ESTOP: return W_ESTOP;
    default:        return W_NONE;     /* status why events log timing version: no writes */
    }
}

static int is_blank(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* The write is one word (a-z, 0-9) and then blanks only. Returns the word length, or 0. */
static size_t one_word(const char *buf, size_t len) {
    size_t n = 0;

    if (buf == NULL || len == 0 || len > WORD_MAX) {
        return 0;
    }
    while (n < len && ((buf[n] >= 'a' && buf[n] <= 'z') || (buf[n] >= '0' && buf[n] <= '9'))) {
        n++;
    }
    for (size_t k = n; k < len; k++) {
        if (!is_blank(buf[k])) {
            return 0;                             /* includes a NUL byte */
        }
    }
    return n;
}

static int word_is(const char *buf, size_t n, const char *word) {
    return strlen(word) == n && memcmp(buf, word, n) == 0;
}

/* ---- plan: "mv <src> <dst>" or "rm <path>" ------------------------------------------------ */

/* Splits buf into at most 3 tokens separated by spaces or tabs. Returns the count, or -1 if a
 * control byte (a newline included: one line only) or a fourth token turns up, or a token is
 * too long for a path. */
static int tokens(const char *buf, size_t len, const char **tok, size_t *tlen) {
    int n = 0;
    size_t i = 0;

    while (i < len) {
        if (buf[i] == ' ' || buf[i] == '	') {
            i++;
            continue;
        }
        if (n == 3) {
            return -1;
        }
        tok[n] = buf + i;
        while (i < len && buf[i] != ' ' && buf[i] != '	') {
            unsigned char c = (unsigned char)buf[i];
            if (c < 0x20 || c == 0x7F) {
                return -1;
            }
            i++;
        }
        tlen[n] = (size_t)(buf + i - tok[n]);
        if (tlen[n] >= WFS_CTL_PATH_MAX) {
            return -1;
        }
        n++;
    }
    return n;
}

static int parse_plan(const char *buf, size_t len, ctl_write_t *out) {
    const char *tok[3];
    size_t tl[3];
    int n;

    if (buf == NULL || len == 0 || len > LINE_MAX_BYTES) {
        return EINVAL;
    }
    while (len > 0 && is_blank(buf[len - 1])) {
        len--;                                   /* the newline echo adds, or CR LF */
    }
    if ((n = tokens(buf, len, tok, tl)) < 2) {
        return EINVAL;
    }
    if (n == 3 && word_is(tok[0], tl[0], "mv")) {
        out->action = CTLA_PLAN_MV;
        memcpy(out->src, tok[1], tl[1]);
        memcpy(out->dst, tok[2], tl[2]);
        return 0;
    }
    if (n == 2 && word_is(tok[0], tl[0], "rm")) {
        out->action = CTLA_PLAN_RM;
        memcpy(out->src, tok[1], tl[1]);
        return 0;
    }
    return EINVAL;
}

/* ---- the entry point -------------------------------------------------------------------- */

/* Sets the why sentence and the "nothing to do" action; returns err. */
static int refuse(ctl_write_t *out, int err, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

static int refuse(ctl_write_t *out, int err, const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(out->why, sizeof out->why, fmt, ap);
    va_end(ap);
    out->action = CTLA_NONE;
    return err;
}

static int deny_operator(ctl_write_t *out, res_ctl_e ctl, const wfs_cred_t *cred,
                         const char *verb) {
    return refuse(out, EACCES, ".wfs/%s can be %s by an operator only. You are uid %u.\n",
                  resolve_ctl_name(ctl), verb, cred != NULL ? (unsigned)cred->uid : 0u);
}

static int parse_estop(const wfs_cred_t *cred, uint32_t operator_gid, const char *buf, size_t len,
                       ctl_write_t *out) {
    size_t n = one_word(buf, len);

    if (n > 0 && word_is(buf, n, "1")) {
        out->action = CTLA_ESTOP_SET;     /* FS-81: nobody is asked for anything, in any mode */
        return 0;
    }
    if (n > 0 && word_is(buf, n, "0")) {
        if (!perm_is_operator(cred, operator_gid)) {
            return deny_operator(out, CTL_ESTOP, cred, "cleared");
        }
        out->action = CTLA_ESTOP_CLEAR;
        return 0;
    }
    return refuse(out, EINVAL, ".wfs/estop takes 0 or 1.\n");
}

static int parse_mode(const ctl_state_t *st, const char *buf, size_t len, ctl_write_t *out) {
    size_t n = one_word(buf, len);

    for (int m = 0; n > 0 && m < CMODE_COUNT; m++) {
        if (!word_is(buf, n, mode_word[m])) {
            continue;
        }
        if (m == CMODE_ACT && (st == NULL || st->latch_stopped)) {
            return refuse(out, EBUSY, "The emergency stop is set. The mode cannot be act until "
                                      "an operator clears it.\n");        /* FS-85 */
        }
        out->action = CTLA_SET_MODE;
        out->mode = (ctl_mode_e)m;
        return 0;
    }
    return refuse(out, EINVAL, ".wfs/mode takes observe, simulate or act.\n");
}

static int parse_rules(const char *buf, size_t len, ctl_write_t *out) {
    if (len > WFS_RULES_MAX_BYTES || (len > 0 && buf == NULL)) {
        return refuse(out, EINVAL, ".wfs/rules holds at most %u bytes.\n",
                      (unsigned)WFS_RULES_MAX_BYTES);
    }
    if (len > 0 && memchr(buf, '\0', len) != NULL) {
        return refuse(out, EINVAL, ".wfs/rules must be text without NUL bytes.\n");
    }
    out->action = CTLA_RULES_RELOAD;
    out->rules = buf;                     /* as it is: "bad rules keep the old" is the referee's */
    out->rules_len = len;
    return 0;
}

int ctl_parse_write(res_ctl_e ctl, const wfs_cred_t *cred, uint32_t operator_gid,
                    const ctl_state_t *st, const char *buf, size_t len, ctl_write_t *out) {
    writer_e who = writer_of(ctl);

    if (out == NULL) {
        return EINVAL;
    }
    memset(out, 0, sizeof *out);
    if (who == W_NONE) {
        /* spec silent: the errno for a write to a read-only control file. EACCES, as a mode of
         * 0444 or 0440 gives an ordinary user; used for root too so the answer is one. */
        return refuse(out, EACCES, ".wfs/%s is read-only.\n",
                      resolve_ctl_name(ctl) != NULL ? resolve_ctl_name(ctl) : "that file");
    }
    if (who == W_ESTOP) {
        return parse_estop(cred, operator_gid, buf, len, out);
    }
    if (who == W_OPERATOR && !perm_is_operator(cred, operator_gid)) {
        return deny_operator(out, ctl, cred, "changed");
    }
    if (who == W_ANYONE) {
        return parse_plan(buf, len, out)
                   ? refuse(out, EINVAL, ".wfs/plan takes 'mv <src> <dst>' or 'rm <path>'.\n")
                   : 0;
    }
    return ctl == CTL_MODE ? parse_mode(st, buf, len, out) : parse_rules(buf, len, out);
}

/* ---- reads and sentences ---------------------------------------------------------------- */

int ctl_format_mode(ctl_mode_e mode, char *buf, size_t n) {
    int k;

    if (buf == NULL || n == 0 || (unsigned)mode >= CMODE_COUNT) {
        return -1;
    }
    k = snprintf(buf, n, "%s\n", mode_word[mode]);
    if (k < 0 || (size_t)k >= n) {
        buf[0] = '\0';
        return -1;
    }
    return k;
}

int ctl_format_estop(int stopped, char *buf, size_t n) {
    int k;

    if (buf == NULL || n == 0) {
        return -1;
    }
    k = snprintf(buf, n, "%d\n", stopped ? 1 : 0);
    if (k < 0 || (size_t)k >= n) {
        buf[0] = '\0';
        return -1;
    }
    return k;
}

int ctl_rules_fail_why(uint32_t line, char *buf, size_t n) {
    int k;

    if (buf == NULL || n == 0) {
        return -1;
    }
    /* spec silent: the wording. FS-84 asks for the line number and the old rules staying. */
    if (line > 0) {
        k = snprintf(buf, n, ".wfs/rules line %u was not understood. The previous rules stay "
                             "active.\n", (unsigned)line);
    } else {
        k = snprintf(buf, n, ".wfs/rules were not understood. The previous rules stay active.\n");
    }
    if (k < 0 || (size_t)k >= n) {
        buf[0] = '\0';
        return -1;
    }
    return k;
}

/* ---- per-caller texts (FS-83) ----------------------------------------------------------- */

void ctl_texts_init(ctl_texts_t *t) {
    if (t != NULL) {
        memset(t, 0, sizeof *t);
    }
}

static ctl_slot_t *find_slot(const ctl_texts_t *t, uint32_t uid) {
    for (int i = 0; i < WFS_CTL_CALLERS_MAX; i++) {
        if (t->slot[i].used && t->slot[i].uid == uid) {
            return (ctl_slot_t *)&t->slot[i];
        }
    }
    return NULL;
}

static char *text_of(ctl_slot_t *s, ctl_text_e which, size_t *cap) {
    *cap = which == CTX_PLAN ? sizeof s->plan : sizeof s->why;
    return which == CTX_PLAN ? s->plan : s->why;
}

void ctl_text_set(ctl_texts_t *t, ctl_text_e which, uint32_t uid, const char *text) {
    ctl_slot_t *s;
    char *dst;
    size_t cap, i;

    if (t == NULL || text == NULL || (which != CTX_WHY && which != CTX_PLAN)) {
        return;
    }
    s = find_slot(t, uid);
    if (s == NULL) {
        s = &t->slot[0];                          /* a free slot, else the oldest one */
        for (int k = 0; k < WFS_CTL_CALLERS_MAX; k++) {
            if (!t->slot[k].used) {
                s = &t->slot[k];
                break;
            }
            if (t->slot[k].stamp < s->stamp) {
                s = &t->slot[k];
            }
        }
        memset(s, 0, sizeof *s);
        s->used = 1;
        s->uid = uid;
    }
    dst = text_of(s, which, &cap);
    for (i = 0; i + 1 < cap && text[i] != '\0'; i++) {
        unsigned char c = (unsigned char)text[i];
        /* Newline stays (the text has lines). Every other control byte, and every byte of 0x80 or
         * above, becomes '?': no raw UTF-8 or escape sequence in why text (SEC-07). */
        dst[i] = ((c < 0x20 && c != '\n') || c >= 0x7F) ? '?' : (char)c;
    }
    dst[i] = '\0';
    s->stamp = ++t->clock;
}

int ctl_text_get(const ctl_texts_t *t, ctl_text_e which, uint32_t uid, char *out, size_t n) {
    ctl_slot_t *s;
    const char *src;
    size_t cap, len, c;

    if (out != NULL && n > 0) {
        out[0] = '\0';
    }
    if (t == NULL || out == NULL || n == 0 || (which != CTX_WHY && which != CTX_PLAN)
        || (s = find_slot(t, uid)) == NULL) {
        return 0;
    }
    src = text_of(s, which, &cap);
    len = strlen(src);
    c = len < n - 1 ? len : n - 1;
    memcpy(out, src, c);
    out[c] = '\0';
    return (int)len;
}

void ctl_text_clear(ctl_texts_t *t, ctl_text_e which, uint32_t uid) {
    ctl_slot_t *s;
    size_t cap;

    if (t == NULL || (which != CTX_WHY && which != CTX_PLAN) || (s = find_slot(t, uid)) == NULL) {
        return;
    }
    text_of(s, which, &cap)[0] = '\0';
    if (s->why[0] == '\0' && s->plan[0] == '\0') {
        memset(s, 0, sizeof *s);                  /* nothing left: free the slot */
    }
}
