// SOURCES: qnx/tree/control_logic.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/eyes/color.c
/* tests/unit/test_tree_control.c -- the .wfs control files as pure functions. Each group of
 * checks names the filesystem-spec id it covers: FS-81 (stop from anyone), FS-83 (per-caller
 * why and plan), FS-84 (rules failure sentence), FS-85 (act refused while stopped), the
 * "who may write" column of section 6, and the rule that a write is bounded and never echoed. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/control_logic.h"
#include "ut.h"

#define OP_GID 200u

static const wfs_cred_t ROOT = { 0, 0, 0, { 0 } };
static const wfs_cred_t OPER = { 1001, 100, 1, { OP_GID } };      /* operator by a second group */
static const wfs_cred_t OPER_PRIMARY = { 1003, OP_GID, 0, { 0 } };  /* operator by primary group */
static const wfs_cred_t PLAIN = { 1002, 100, 2, { 100, 300 } };
static const wfs_cred_t NOBODY = { 65534, 65534, 0, { 0 } };
/* 8 groups, none 200 */
static const wfs_cred_t MANY = { 1004, 100, 8, { 1, 2, 3, 4, 5, 6, 7, 9 } };

static const ctl_state_t RUNNING = { 0 };
static const ctl_state_t STOPPED = { 1 };

static int write_to(res_ctl_e ctl, const wfs_cred_t *who, const ctl_state_t *st, const char *text,
                    ctl_write_t *out) {
    return ctl_parse_write(ctl, who, OP_GID, st, text, strlen(text), out);
}

static void expect_refused(int rc, int want, const ctl_write_t *w) {
    CHECK_EQ_INT(rc, want);
    CHECK_EQ_INT(w->action, CTLA_NONE);
    CHECK(strlen(w->why) > 0);
    CHECK(w->why[strlen(w->why) - 1] == '\n');             /* content.md 4.1: ends with a newline */
}

/* FS-81: a write of 1 to estop is accepted from any user, in any state. */
static void test_stop_from_anyone(void) {
    const wfs_cred_t *users[] = { &ROOT, &OPER, &OPER_PRIMARY, &PLAIN, &NOBODY, &MANY, NULL };
    const ctl_state_t *states[] = { &RUNNING, &STOPPED, NULL };
    const char *texts[] = { "1", "1\n", "1 \r\n", "1\t", "1   " };
    ctl_write_t w;

    for (size_t u = 0; u < sizeof users / sizeof users[0]; u++) {
        for (size_t s = 0; s < sizeof states / sizeof states[0]; s++) {
            for (size_t t = 0; t < sizeof texts / sizeof texts[0]; t++) {
                CHECK_EQ_INT(write_to(CTL_ESTOP, users[u], states[s], texts[t], &w), 0);
                CHECK_EQ_INT(w.action, CTLA_ESTOP_SET);
                CHECK_STR_EQ(w.why, "");
            }
        }
    }
    /* the operator group id is irrelevant to a stop: any value, even a clashing one */
    CHECK_EQ_INT(ctl_parse_write(CTL_ESTOP, &PLAIN, 0, &RUNNING, "1", 1, &w), 0);
    CHECK_EQ_INT(ctl_parse_write(CTL_ESTOP, &PLAIN, 99999, &STOPPED, "1\n", 2, &w), 0);
    CHECK_EQ_INT(w.action, CTLA_ESTOP_SET);
}

/* Section 6, estop: "0" re-arms and is for operator only; everything else is EINVAL. */
static void test_rearm_and_estop_syntax(void) {
    ctl_write_t w;
    static const char *const bad[] = { "", " 1", " 0", "01", "00", "10", "11", "2", "-1", "+1",
                                       "on", "stop", "STOP", "true", "1x", "x1", "1\n1", "0 1",
                                       "1,", "\xEF\xBC\x91" };

    CHECK_EQ_INT(write_to(CTL_ESTOP, &OPER, &STOPPED, "0", &w), 0);
    CHECK_EQ_INT(w.action, CTLA_ESTOP_CLEAR);
    CHECK_EQ_INT(write_to(CTL_ESTOP, &OPER_PRIMARY, &STOPPED, "0\n", &w), 0);
    CHECK_EQ_INT(w.action, CTLA_ESTOP_CLEAR);
    CHECK_EQ_INT(write_to(CTL_ESTOP, &ROOT, &STOPPED, "0", &w), 0);
    CHECK_EQ_INT(w.action, CTLA_ESTOP_CLEAR);
    expect_refused(write_to(CTL_ESTOP, &PLAIN, &STOPPED, "0", &w), EACCES, &w);  /* operator only */
    expect_refused(write_to(CTL_ESTOP, &NOBODY, &STOPPED, "0\n", &w), EACCES, &w);
    expect_refused(write_to(CTL_ESTOP, &MANY, &STOPPED, "0", &w), EACCES, &w);
    expect_refused(write_to(CTL_ESTOP, NULL, &STOPPED, "0", &w), EACCES, &w);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect_refused(write_to(CTL_ESTOP, &OPER, &RUNNING, bad[i], &w), EINVAL, &w);
        expect_refused(write_to(CTL_ESTOP, &PLAIN, &RUNNING, bad[i], &w), EINVAL, &w);
    }
    expect_refused(ctl_parse_write(CTL_ESTOP, &OPER, OP_GID, &RUNNING, "1\0", 2, &w), EINVAL, &w);
    expect_refused(ctl_parse_write(CTL_ESTOP, &OPER, OP_GID, &RUNNING, "\0", 1, &w), EINVAL, &w);
    expect_refused(ctl_parse_write(CTL_ESTOP, &OPER, OP_GID, &RUNNING, NULL, 0, &w), EINVAL, &w);
}

/* A "1" among a flood of blanks is still bounded: past 32 bytes it is not accepted. */
static void test_estop_bounded(void) {
    char big[200];
    ctl_write_t w;

    memset(big, ' ', sizeof big);
    big[0] = '1';
    CHECK_EQ_INT(ctl_parse_write(CTL_ESTOP, &PLAIN, OP_GID, &RUNNING, big, 32, &w), 0);
    CHECK_EQ_INT(ctl_parse_write(CTL_ESTOP, &PLAIN, OP_GID, &RUNNING, big, 33, &w), EINVAL);
    CHECK_EQ_INT(ctl_parse_write(CTL_ESTOP, &PLAIN, OP_GID, &RUNNING, big, sizeof big, &w), EINVAL);
}

/* Section 6 and content.md 6.2: mode takes exactly observe, simulate or act; operator only. */
static void test_mode_writes(void) {
    static const char *const words[] = { "observe", "simulate", "act" };
    static const char *const bad[] = { "", " act", "ACT", "Act", "acts", "ac", "observe simulate",
                                       "obs", "simulate1", "0", "1", "stop", "act;", "act\n\n x" };
    ctl_write_t w;

    for (int m = 0; m < 3; m++) {
        char nl[32];
        CHECK_EQ_INT(write_to(CTL_MODE, &OPER, &RUNNING, words[m], &w), 0);
        CHECK_EQ_INT(w.action, CTLA_SET_MODE);
        CHECK_EQ_INT(w.mode, m);
        snprintf(nl, sizeof nl, "%s\n", words[m]);                  /* what echo writes */
        CHECK_EQ_INT(write_to(CTL_MODE, &OPER, &RUNNING, nl, &w), 0);
        CHECK_EQ_INT(w.mode, m);
        CHECK_EQ_INT(write_to(CTL_MODE, &ROOT, &RUNNING, words[m], &w), 0);
        CHECK_EQ_INT(write_to(CTL_MODE, &OPER_PRIMARY, &RUNNING, words[m], &w), 0);
        expect_refused(write_to(CTL_MODE, &PLAIN, &RUNNING, words[m], &w), EACCES, &w);
        expect_refused(write_to(CTL_MODE, NULL, &RUNNING, words[m], &w), EACCES, &w);
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect_refused(write_to(CTL_MODE, &OPER, &RUNNING, bad[i], &w), EINVAL, &w);
        CHECK_EQ_INT(w.mode, 0);                                    /* no half-parsed mode leaks */
    }
    expect_refused(ctl_parse_write(CTL_MODE, &OPER, OP_GID, &RUNNING, "act\0", 4, &w), EINVAL, &w);
    expect_refused(ctl_parse_write(CTL_MODE, &OPER, OP_GID, &RUNNING, NULL, 0, &w), EINVAL, &w);
    /* a non-operator is told no before being told the text is wrong (fixed check order) */
    expect_refused(write_to(CTL_MODE, &PLAIN, &RUNNING, "rubbish", &w), EACCES, &w);
}

/* FS-85: act is refused with EBUSY while the latch is stopped and not re-armed. */
static void test_act_refused_while_stopped(void) {
    ctl_write_t w;

    expect_refused(write_to(CTL_MODE, &OPER, &STOPPED, "act", &w), EBUSY, &w);
    expect_refused(write_to(CTL_MODE, &ROOT, &STOPPED, "act\n", &w), EBUSY, &w);
    expect_refused(write_to(CTL_MODE, &OPER, NULL, "act", &w), EBUSY, &w);       /* unknown: safe */
    CHECK_EQ_INT(write_to(CTL_MODE, &OPER, &RUNNING, "act", &w), 0);             /* re-armed: ok */
    CHECK_EQ_INT(w.mode, CMODE_ACT);
    CHECK_EQ_INT(write_to(CTL_MODE, &OPER, &STOPPED, "observe", &w), 0);  /* only act is held */
    CHECK_EQ_INT(write_to(CTL_MODE, &OPER, &STOPPED, "simulate", &w), 0);
    CHECK_EQ_INT(w.mode, CMODE_SIMULATE);
    /* permission first */
    expect_refused(write_to(CTL_MODE, &PLAIN, &STOPPED, "act", &w), EACCES, &w);
    CHECK(strstr(w.why, "operator") != NULL);
}

/* Section 6 "Write accepts" / "Who may write": the read-only files take no write. */
static void test_read_only_files(void) {
    static const res_ctl_e ro[] = { CTL_STATUS, CTL_WHY, CTL_EVENTS, CTL_LOG, CTL_TIMING,
                                    CTL_VERSION };
    const wfs_cred_t *users[] = { &ROOT, &OPER, &PLAIN, NULL };
    ctl_write_t w;

    for (size_t i = 0; i < sizeof ro / sizeof ro[0]; i++) {
        for (size_t u = 0; u < sizeof users / sizeof users[0]; u++) {
            expect_refused(write_to(ro[i], users[u], &RUNNING, "1", &w), EACCES, &w);
            expect_refused(write_to(ro[i], users[u], &RUNNING, "act", &w), EACCES, &w);
            expect_refused(write_to(ro[i], users[u], &RUNNING, "mv a b", &w), EACCES, &w);
        }
    }
    expect_refused(write_to(CTL_COUNT, &ROOT, &RUNNING, "1", &w), EACCES, &w);
    expect_refused(write_to((res_ctl_e)-1, &ROOT, &RUNNING, "1", &w), EACCES, &w);
    CHECK_EQ_INT(ctl_parse_write(CTL_MODE, &ROOT, OP_GID, &RUNNING, "act", 3, NULL), EINVAL);
}

/* Section 6 rules: whole text, operator only, bounded; handed on as it is (FS-84's referee). */
static void test_rules_writes(void) {
    static char big[WFS_RULES_MAX_BYTES + 8];
    const char *text = "deny group=students place=bench\r\n# comment \xC3\xA9\n";
    ctl_write_t w;

    CHECK_EQ_INT(ctl_parse_write(CTL_RULES, &OPER, OP_GID, &RUNNING, text, strlen(text), &w), 0);
    CHECK_EQ_INT(w.action, CTLA_RULES_RELOAD);
    CHECK(w.rules == text);                                       /* the same bytes, not a copy */
    CHECK_EQ_INT((long long)w.rules_len, (long long)strlen(text));
    CHECK_EQ_INT(ctl_parse_write(CTL_RULES, &ROOT, OP_GID, &STOPPED, text, strlen(text), &w), 0);
    expect_refused(ctl_parse_write(CTL_RULES, &PLAIN, OP_GID, &RUNNING, text, strlen(text), &w),
                   EACCES, &w);
    expect_refused(ctl_parse_write(CTL_RULES, NULL, OP_GID, &RUNNING, text, strlen(text), &w),
                   EACCES, &w);

    CHECK_EQ_INT(ctl_parse_write(CTL_RULES, &OPER, OP_GID, &RUNNING, "", 0, &w), 0);  /* no rules */
    CHECK_EQ_INT(w.action, CTLA_RULES_RELOAD);
    CHECK_EQ_INT((long long)w.rules_len, 0);
    memset(big, 'x', sizeof big);
    CHECK_EQ_INT(ctl_parse_write(CTL_RULES, &OPER, OP_GID, &RUNNING, big, WFS_RULES_MAX_BYTES, &w),
                 0);
    CHECK_EQ_INT((long long)w.rules_len, WFS_RULES_MAX_BYTES);
    expect_refused(ctl_parse_write(CTL_RULES, &OPER, OP_GID, &RUNNING, big,
                                   WFS_RULES_MAX_BYTES + 1, &w), EINVAL, &w);
    expect_refused(ctl_parse_write(CTL_RULES, &OPER, OP_GID, &RUNNING, big, sizeof big, &w),
                   EINVAL, &w);
    CHECK(w.rules == NULL && w.rules_len == 0);  /* nothing half-set on a refusal */
    expect_refused(ctl_parse_write(CTL_RULES, &OPER, OP_GID, &RUNNING, "a\0b", 3, &w), EINVAL, &w);
    expect_refused(ctl_parse_write(CTL_RULES, &OPER, OP_GID, &RUNNING, NULL, 5, &w), EINVAL, &w);
    CHECK_EQ_INT(ctl_parse_write(CTL_RULES, &OPER, OP_GID, &RUNNING, NULL, 0, &w), 0);
}

/* FS-84: the sentence after a failed rules write carries the failing line number. */
static void test_rules_failure_sentence(void) {
    char buf[200], tiny[10];
    int n;

    n = ctl_rules_fail_why(7, buf, sizeof buf);
    CHECK_EQ_INT(n, (int)strlen(buf));
    CHECK(strstr(buf, "line 7 ") != NULL);                        /* FS-84: the line number */
    CHECK(strstr(buf, "previous rules stay active") != NULL);     /* FS-84: the old rules stay */
    CHECK(buf[n - 1] == '\n');
    n = ctl_rules_fail_why(4000000000u, buf, sizeof buf);
    CHECK(strstr(buf, "line 4000000000 ") != NULL);
    n = ctl_rules_fail_why(0, buf, sizeof buf);                   /* the referee gave no line */
    CHECK(strstr(buf, "line") == NULL && n > 0);
    CHECK(strstr(buf, "previous rules stay active") != NULL);
    CHECK_EQ_INT(ctl_rules_fail_why(7, tiny, sizeof tiny), -1);
    CHECK_EQ_INT(ctl_rules_fail_why(7, buf, 0), -1);
    CHECK_EQ_INT(ctl_rules_fail_why(7, NULL, 20), -1);
    CHECK_EQ_INT(ctl_rules_fail_why(7, buf, 56) > 0 || ctl_rules_fail_why(7, buf, 56) == -1, 1);
}

static void expect_plan(const char *text, ctl_action_e action, const char *src, const char *dst) {
    ctl_write_t w;

    CHECK_EQ_INT(write_to(CTL_PLAN, &PLAIN, &RUNNING, text, &w), 0);
    CHECK_EQ_INT(w.action, action);
    CHECK_STR_EQ(w.src, src);
    CHECK_STR_EQ(w.dst, dst);
    CHECK_STR_EQ(w.why, "");
}

/* Section 6 plan: "mv <src> <dst>" or "rm <path>", from anyone; the glue checks the rest. */
static void test_plan_writes(void) {
    static char path255[256], long_line[1200];
    ctl_write_t w;

    expect_plan("mv shelf/gear orders/1042", CTLA_PLAN_MV, "shelf/gear", "orders/1042");
    expect_plan("mv shelf/gear orders/1042\n", CTLA_PLAN_MV, "shelf/gear", "orders/1042");
    expect_plan("  mv\t shelf/gear   orders/1042 \r\n", CTLA_PLAN_MV, "shelf/gear", "orders/1042");
    expect_plan("rm shelf/gear", CTLA_PLAN_RM, "shelf/gear", "");
    expect_plan("rm shelf/gear\n", CTLA_PLAN_RM, "shelf/gear", "");
    expect_plan("mv /world/shelf/gear /world/bin", CTLA_PLAN_MV, "/world/shelf/gear", "/world/bin");
    expect_plan("mv ../x ..", CTLA_PLAN_MV, "../x", "..");  /* the resolver clamps; not our job */
    /* no credentials needed to ask */
    CHECK_EQ_INT(write_to(CTL_PLAN, NULL, NULL, "mv a b", &w), 0);
    CHECK_EQ_INT(write_to(CTL_PLAN, &NOBODY, &STOPPED, "rm a", &w), 0);

    static const char *const bad[] = { "", "\n", " ", "mv", "mv a", "mv a b c", "rm", "rm a b",
        "cp a b", "MV a b", "Mv a b", "mvx a b", "mv\x01 a b", "mv a\x01 b", "mv a b\x7f",
        "mv a b\nmv c d", "mv a b\n\nrm c", "rm a\nrm b", "1", "mv\n a b",
        "\nmv a b", "mv a\r b", "mv a\rb c", "rm \ta\n b" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect_refused(write_to(CTL_PLAN, &PLAIN, &RUNNING, bad[i], &w), EINVAL, &w);
        CHECK_STR_EQ(w.src, "");                                  /* nothing half-parsed leaks */
        CHECK_STR_EQ(w.dst, "");
    }
    expect_refused(ctl_parse_write(CTL_PLAN, &PLAIN, OP_GID, &RUNNING, "mv a\0 b", 7, &w),
                   EINVAL, &w);
    expect_refused(ctl_parse_write(CTL_PLAN, &PLAIN, OP_GID, &RUNNING, NULL, 0, &w), EINVAL, &w);

    memset(path255, 'a', 255);                                    /* 255 bytes + NUL fits a path */
    snprintf(long_line, sizeof long_line, "rm %s", path255);
    CHECK_EQ_INT(write_to(CTL_PLAN, &PLAIN, &RUNNING, long_line, &w), 0);
    CHECK_EQ_INT((long long)strlen(w.src), 255);
    snprintf(long_line, sizeof long_line, "rm %sb", path255);     /* 256: one too many */
    expect_refused(write_to(CTL_PLAN, &PLAIN, &RUNNING, long_line, &w), EINVAL, &w);
    memset(long_line, 'a', sizeof long_line - 1);                 /* a line far beyond any bound */
    long_line[sizeof long_line - 1] = '\0';
    memcpy(long_line, "mv ", 3);
    expect_refused(write_to(CTL_PLAN, &PLAIN, &RUNNING, long_line, &w), EINVAL, &w);

    /* two paths of 255 bytes: the longest honest line is 514; the bound on a line is 520 */
    int n = snprintf(long_line, sizeof long_line, "mv %s %s", path255, path255);
    CHECK_EQ_INT(n, 514);
    CHECK_EQ_INT(write_to(CTL_PLAN, &PLAIN, &RUNNING, long_line, &w), 0);
    CHECK_EQ_INT((long long)strlen(w.dst), 255);
    memset(long_line + n, ' ', 6);                                /* 520 bytes: still inside */
    CHECK_EQ_INT(ctl_parse_write(CTL_PLAN, &PLAIN, OP_GID, &RUNNING, long_line, 520, &w), 0);
    memset(long_line + n, ' ', 7);                                /* 521 bytes: one past */
    expect_refused(ctl_parse_write(CTL_PLAN, &PLAIN, OP_GID, &RUNNING, long_line, 521, &w),
                   EINVAL, &w);
}

static int printable_sentence(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || s[n - 1] != '\n') {
        return 0;
    }
    for (size_t i = 0; i + 1 < n; i++) {
        if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] >= 0x7F) {
            return 0;                       /* nothing from the input, nothing unprintable */
        }
    }
    return 1;
}

/* A write is never echoed: a hostile text with a marker in it never comes back in a sentence. */
static void test_never_echoed(void) {
    static const char *const hostile[] = {
        "XYZZY", "XYZZY\n", "mv XYZZY\x01 b", "mv XYZZY", "rm XYZZY b", "act XYZZY",
        "XYZZY %s %n %x", "\x1b[31mXYZZY", "XYZZY\r\nHTTP/1.1 200", "0 XYZZY", "1 XYZZY",
        "mv a b XYZZY", "../../XYZZY", "XYZZY\0abc",
    };
    ctl_write_t w;

    for (size_t i = 0; i < sizeof hostile / sizeof hostile[0]; i++) {
        size_t len = strlen(hostile[i]);
        if (i == sizeof hostile / sizeof hostile[0] - 1) {
            len = 10;  /* the one with an embedded NUL */
        }
        for (int c = 0; c < CTL_COUNT; c++) {
            const wfs_cred_t *users[] = { &PLAIN, &OPER };
            for (int u = 0; u < 2; u++) {
                int rc = ctl_parse_write((res_ctl_e)c, users[u], OP_GID, &STOPPED, hostile[i],
                                         len, &w);
                if (rc != 0) {
                    CHECK(strstr(w.why, "XYZZY") == NULL);
                    CHECK(printable_sentence(w.why));
                    CHECK(strlen(w.why) < WFS_WHY_LEN);
                }
            }
        }
    }
}

/* Whatever bytes arrive, an action only ever touches the file that was written to. */
static uint64_t rng_state = 0x243F6A8885A308D3ull;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static int allowed(res_ctl_e c, ctl_action_e a) {
    switch (c) {
    case CTL_MODE:  return a == CTLA_SET_MODE;
    case CTL_ESTOP: return a == CTLA_ESTOP_SET || a == CTLA_ESTOP_CLEAR;
    case CTL_PLAN:  return a == CTLA_PLAN_MV || a == CTLA_PLAN_RM;
    case CTL_RULES: return a == CTLA_RULES_RELOAD;
    default:        return 0;
    }
}

static void test_fuzz_addressed_file_only(void) {
    static const char pieces[][10] = { "mv", "rm", " ", "\t", "\n", "act", "observe", "simulate",
                                       "0", "1", "a/b", "..", "\x01", "\xff", "", "x" };
    const wfs_cred_t *users[] = { &ROOT, &OPER, &PLAIN, NULL };
    int stops = 0, bad = 0;

    for (int iter = 0; iter < 20000; iter++) {
        char buf[96];
        size_t len = 0;
        unsigned parts = rng() % 7;
        for (unsigned p = 0; p < parts && len + 12 < sizeof buf; p++) {
            const char *piece = pieces[rng() % (sizeof pieces / sizeof pieces[0])];
            len += (size_t)snprintf(buf + len, sizeof buf - len, "%s", piece);
        }
        if (rng() % 5 == 0 && len < sizeof buf) {
            buf[len++] = (char)rng();                              /* any byte, NUL included */
        }
        for (int c = 0; c < CTL_COUNT; c++) {
            for (size_t u = 0; u < 4; u++) {
                ctl_write_t w;
                const ctl_state_t *st = rng() % 2 ? &RUNNING : &STOPPED;
                int rc = ctl_parse_write((res_ctl_e)c, users[u], OP_GID, st, buf, len, &w);

                if (rc == 0) {
                    if (!allowed((res_ctl_e)c, w.action) || w.why[0] != '\0') {
                        bad++;
                    }
                    if (w.action == CTLA_ESTOP_SET) {
                        stops++;                                   /* only "1" plus blanks stops */
                        size_t k = 0;
                        while (k < len && buf[k] != '1') {
                            k++;
                        }
                        if (len == 0 || buf[0] != '1') {
                            bad++;
                        }
                        for (k = 1; k < len; k++) {
                            if (strchr(" \t\r\n", buf[k]) == NULL || buf[k] == '\0') {
                                bad++;
                            }
                        }
                    }
                    if (w.action == CTLA_SET_MODE && c != CTL_MODE) {
                        bad++;
                    }
                } else if (w.action != CTLA_NONE || !printable_sentence(w.why)
                           || (rc != EACCES && rc != EINVAL && rc != EBUSY)) {
                    bad++;
                }
            }
        }
    }
    CHECK_EQ_INT(bad, 0);
    CHECK(stops > 0);  /* the generator did reach a stop */
}

/* Content.md 6.2 and 6.3: what a read of mode and estop returns. */
static void test_read_formats(void) {
    char buf[16];

    CHECK_EQ_INT(ctl_format_mode(CMODE_OBSERVE, buf, sizeof buf), 8);
    CHECK_STR_EQ(buf, "observe\n");
    CHECK_EQ_INT(ctl_format_mode(CMODE_SIMULATE, buf, sizeof buf), 9);
    CHECK_STR_EQ(buf, "simulate\n");
    CHECK_EQ_INT(ctl_format_mode(CMODE_ACT, buf, sizeof buf), 4);
    CHECK_STR_EQ(buf, "act\n");
    CHECK_EQ_INT(ctl_format_mode(CMODE_ACT, buf, 5), 4);           /* exact fit */
    CHECK_EQ_INT(ctl_format_mode(CMODE_ACT, buf, 4), -1);
    CHECK_STR_EQ(buf, "");
    CHECK_EQ_INT(ctl_format_mode(CMODE_COUNT, buf, sizeof buf), -1);
    CHECK_EQ_INT(ctl_format_mode((ctl_mode_e)-1, buf, sizeof buf), -1);
    CHECK_EQ_INT(ctl_format_mode(CMODE_ACT, NULL, 8), -1);
    CHECK_EQ_INT(ctl_format_mode(CMODE_ACT, buf, 0), -1);
    CHECK_EQ_INT(ctl_format_estop(0, buf, sizeof buf), 2);
    CHECK_STR_EQ(buf, "0\n");
    CHECK_EQ_INT(ctl_format_estop(1, buf, sizeof buf), 2);
    CHECK_STR_EQ(buf, "1\n");
    CHECK_EQ_INT(ctl_format_estop(77, buf, sizeof buf), 2);        /* any non-zero is stopped */
    CHECK_STR_EQ(buf, "1\n");
    CHECK_EQ_INT(ctl_format_estop(1, buf, 3), 2);
    CHECK_EQ_INT(ctl_format_estop(1, buf, 2), -1);
    CHECK_EQ_INT(ctl_format_estop(1, NULL, 8), -1);
    /* what a read says is what a write accepts: a round trip */
    for (int m = 0; m < CMODE_COUNT; m++) {
        ctl_write_t w;
        ctl_format_mode((ctl_mode_e)m, buf, sizeof buf);
        CHECK_EQ_INT(write_to(CTL_MODE, &OPER, &RUNNING, buf, &w), 0);
        CHECK_EQ_INT(w.mode, m);
    }
}

int main(void) {
    test_stop_from_anyone();
    test_rearm_and_estop_syntax();
    test_estop_bounded();
    test_mode_writes();
    test_act_refused_while_stopped();
    test_read_only_files();
    test_rules_writes();
    test_rules_failure_sentence();
    test_plan_writes();
    test_never_echoed();
    test_fuzz_addressed_file_only();
    test_read_formats();
    return UT_DONE();
}
