// SOURCES: qnx/armdrv/hw_cal.c qnx/armdrv/hw_proto.c qnx/common/conf.c
/* tests/unit/test_armdrv_hw_cal.c -- servo calibration and unit conversion (P1-13).
 *
 * The driver must never send motion on garbage: a command that is not a finite position command
 * inside the calibrated range is refused whole, and the outputs stay untouched. The loader must
 * refuse a calibration with a missing or inconsistent number rather than fall back to nominal
 * values. Emulated device, host: nothing here has met a real servo. */
#include <math.h>
#include <string.h>

#include "../../qnx/armdrv/hw_cal.h"
#include "conf.h"
#include "ut.h"

#define NJ WFS_ARM_NJOINTS

static hw_cal_set_t load_example(void) {
    char text[4096];
    hw_cal_set_t c;
    long n = conf_read_file("host/hwemu/hw_cal.example", text, sizeof text);
    CHECK(n > 0);
    char why[96];
    int r = hw_cal_load(&c, text, (size_t)(n > 0 ? n : 0), why, sizeof why);
    if (r != HW_OK) fprintf(stderr, "example: %s\n", why);
    CHECK_EQ_INT(r, HW_OK);
    return c;
}

static wfs_arm_cmd_t cmd_at(const hw_cal_set_t *c, double q_mid) {
    wfs_arm_cmd_t m;
    memset(&m, 0, sizeof m);
    wfs_hdr_init(&m.hdr, WFS_MSG_ARM_CMD, 1);
    m.tick = 1;
    m.mode = WFS_ARM_MODE_POSITION;
    for (int j = 0; j < NJ; j++) m.val[j] = q_mid * 0.5 * (WFS_ARM_Q_MIN[j] + WFS_ARM_Q_MAX[j]);
    m.grip_target_m = 0.04;
    m.grip_force_n = 10.0;
    (void)c;
    return m;
}

static void test_the_example_covers_the_whole_arm(void) {
    hw_cal_set_t c = load_example();
    for (int j = 0; j < NJ; j++) {
        int32_t lo, hi;
        CHECK_EQ_INT(hw_cal_to_raw(&c.ch[j], WFS_ARM_Q_MIN[j], &lo), HW_OK);
        CHECK_EQ_INT(hw_cal_to_raw(&c.ch[j], WFS_ARM_Q_MAX[j], &hi), HW_OK);
        CHECK(lo != hi);
        /* both ends convert back to the joint limit within one count */
        double one = 1.0 / c.ch[j].raw_per_unit;
        CHECK_NEAR(hw_cal_from_raw(&c.ch[j], lo), WFS_ARM_Q_MIN[j], one);
        CHECK_NEAR(hw_cal_from_raw(&c.ch[j], hi), WFS_ARM_Q_MAX[j], one);
    }
    int32_t r;
    CHECK_EQ_INT(hw_cal_to_raw(&c.ch[HW_CH_GRIP], WFS_ARM_GRIP_MIN_M, &r), HW_OK);
    CHECK_EQ_INT(hw_cal_to_raw(&c.ch[HW_CH_GRIP], WFS_ARM_GRIP_MAX_M, &r), HW_OK);
}

static void test_conversion_edges(void) {
    hw_chan_cal_t a = { 3, 1, 2000, 1000.0, 1000, 3000 };
    int32_t r = -7;
    CHECK_EQ_INT(hw_cal_to_raw(&a, 0.0, &r), HW_OK);
    CHECK_EQ_INT(r, 2000);
    CHECK_EQ_INT(hw_cal_to_raw(&a, 1.0, &r), HW_OK);          /* exactly raw_max */
    CHECK_EQ_INT(r, 3000);
    CHECK_EQ_INT(hw_cal_to_raw(&a, -1.0, &r), HW_OK);         /* exactly raw_min */
    CHECK_EQ_INT(r, 1000);
    r = -7;
    CHECK_EQ_INT(hw_cal_to_raw(&a, 1.0006, &r), HW_E_RANGE);  /* one count past, rounded */
    CHECK_EQ_INT(r, -7);                                      /* untouched on failure */
    CHECK_EQ_INT(hw_cal_to_raw(&a, -1.0006, &r), HW_E_RANGE);
    CHECK_EQ_INT(hw_cal_to_raw(&a, 1.0004, &r), HW_OK);       /* rounds back to raw_max */
    CHECK_EQ_INT(r, 3000);
    CHECK_EQ_INT(hw_cal_to_raw(&a, NAN, &r), HW_E_NONFINITE);
    CHECK_EQ_INT(hw_cal_to_raw(&a, INFINITY, &r), HW_E_NONFINITE);
    CHECK_EQ_INT(hw_cal_to_raw(&a, -INFINITY, &r), HW_E_NONFINITE);
    CHECK_EQ_INT(hw_cal_to_raw(&a, 1e300, &r), HW_E_RANGE);
    CHECK_EQ_INT(hw_cal_to_raw(&a, -1e300, &r), HW_E_RANGE);

    a.dir = -1;                                               /* servo mounted the other way */
    CHECK_EQ_INT(hw_cal_to_raw(&a, 0.5, &r), HW_OK);
    CHECK_EQ_INT(r, 1500);
    CHECK_NEAR(hw_cal_from_raw(&a, 1500), 0.5, 1e-12);
    CHECK_NEAR(hw_cal_speed_from_raw(&a, 100), -0.1, 1e-12);
    a.dir = 1;
    CHECK_NEAR(hw_cal_speed_from_raw(&a, 100), 0.1, 1e-12);

    for (int k = -1000; k <= 1000; k += 7) {                  /* raw -> SI -> raw is exact */
        double x = hw_cal_from_raw(&a, 2000 + k);
        CHECK_EQ_INT(hw_cal_to_raw(&a, x, &r), HW_OK);
        CHECK_EQ_INT(r, 2000 + k);
    }
}

static void test_command_conversion(void) {
    hw_cal_set_t c = load_example();
    wfs_arm_cmd_t m = cmd_at(&c, 0.9);
    int32_t raw[HW_NCH];
    uint16_t tq = 0;
    CHECK_EQ_INT(hw_cal_cmd_to_raw(&c, &m, raw, &tq), HW_OK);
    for (int j = 0; j < NJ; j++) CHECK_EQ_INT(raw[j], (int)floor(c.ch[j].zero_raw +
        c.ch[j].dir * m.val[j] * c.ch[j].raw_per_unit + 0.5));
    CHECK_EQ_INT(tq, 400);                                    /* 10 N of 25 N, of 1000 */

    m.grip_force_n = 1000.0;                                  /* more than the hand can give */
    CHECK_EQ_INT(hw_cal_cmd_to_raw(&c, &m, raw, &tq), HW_OK);
    CHECK_EQ_INT(tq, WFS_HW_TORQUE_FULL_RAW);
    m.grip_force_n = 0.0;
    CHECK_EQ_INT(hw_cal_cmd_to_raw(&c, &m, raw, &tq), HW_OK);
    CHECK_EQ_INT(tq, 0);
}

/* Each refusal leaves both outputs exactly as they were. */
static void expect_refused(const hw_cal_set_t *c, const wfs_arm_cmd_t *m, int want) {
    int32_t raw[HW_NCH];
    uint16_t tq = 4321;
    for (int i = 0; i < HW_NCH; i++) raw[i] = -99;
    CHECK_EQ_INT(hw_cal_cmd_to_raw(c, m, raw, &tq), want);
    CHECK_EQ_INT(tq, 4321);
    for (int i = 0; i < HW_NCH; i++) CHECK_EQ_INT(raw[i], -99);
}

static void test_garbage_is_refused_whole(void) {
    hw_cal_set_t c = load_example();
    wfs_arm_cmd_t good = cmd_at(&c, 0.5), m;

    m = good; m.mode = WFS_ARM_MODE_TORQUE;           expect_refused(&c, &m, HW_E_MODE);
    m = good; m.mode = 77;                            expect_refused(&c, &m, HW_E_MODE);
    m = good; m.hdr.type = WFS_MSG_ARM_STATE;         expect_refused(&c, &m, HW_E_ARG);
    m = good; m.hdr.version = 99;                     expect_refused(&c, &m, HW_E_ARG);
    for (int j = 0; j < NJ; j++) {
        m = good; m.val[j] = NAN;                     expect_refused(&c, &m, HW_E_NONFINITE);
        m = good; m.val[j] = INFINITY;                expect_refused(&c, &m, HW_E_NONFINITE);
        m = good; m.val[j] = WFS_ARM_Q_MAX[j] + 0.04; expect_refused(&c, &m, HW_E_RANGE);
        m = good; m.val[j] = WFS_ARM_Q_MIN[j] - 0.04; expect_refused(&c, &m, HW_E_RANGE);
        m = good; m.val[j] = 1e9;                     expect_refused(&c, &m, HW_E_RANGE);
    }
    m = good; m.grip_target_m = NAN;                  expect_refused(&c, &m, HW_E_NONFINITE);
    m = good; m.grip_target_m = 0.2;                  expect_refused(&c, &m, HW_E_RANGE);
    m = good; m.grip_target_m = -0.01;                expect_refused(&c, &m, HW_E_RANGE);
    m = good; m.grip_force_n = NAN;                   expect_refused(&c, &m, HW_E_NONFINITE);
    m = good; m.grip_force_n = -1.0;                  expect_refused(&c, &m, HW_E_NONFINITE);
    m = good; m.grip_force_n = INFINITY;              expect_refused(&c, &m, HW_E_NONFINITE);

    int32_t raw[HW_NCH];
    uint16_t tq;
    CHECK_EQ_INT(hw_cal_cmd_to_raw(NULL, &good, raw, &tq), HW_E_ARG);
    CHECK_EQ_INT(hw_cal_cmd_to_raw(&c, NULL, raw, &tq), HW_E_ARG);
    CHECK_EQ_INT(hw_cal_cmd_to_raw(&c, &good, NULL, &tq), HW_E_ARG);
    CHECK_EQ_INT(hw_cal_cmd_to_raw(&c, &good, raw, NULL), HW_E_ARG);
}

/* A text with every key; one line can then be removed or damaged by the tests below. */
static const char *FULL =
    "hw.big_endian 1\n"
    "hw.reg.goal_pos 99\n"
    "hw.j0.id 1\nhw.j0.dir 1\nhw.j0.zero 2000\nhw.j0.scale 600.5\nhw.j0.min 100\nhw.j0.max 4000\n"
    "hw.j1.id 2\nhw.j1.dir -1\nhw.j1.zero 2000\nhw.j1.scale 600.5\nhw.j1.min 100\nhw.j1.max 4000\n"
    "hw.j2.id 3\nhw.j2.dir 1\nhw.j2.zero 2000\nhw.j2.scale 600.5\nhw.j2.min 100\nhw.j2.max 4000\n"
    "hw.j3.id 4\nhw.j3.dir 1\nhw.j3.zero 2000\nhw.j3.scale 600.5\nhw.j3.min 100\nhw.j3.max 4000\n"
    "hw.j4.id 5\nhw.j4.dir 1\nhw.j4.zero 2000\nhw.j4.scale 600.5\nhw.j4.min 100\nhw.j4.max 4000\n"
    "hw.j5.id 6\nhw.j5.dir 1\nhw.j5.zero 2000\nhw.j5.scale 600.5\nhw.j5.min 100\nhw.j5.max 4000\n"
    "hw.j6.id 7\nhw.j6.dir 1\nhw.j6.zero 2000\nhw.j6.scale 600.5\nhw.j6.min 100\nhw.j6.max 4000\n"
    "hw.grip.id 8\nhw.grip.dir 1\nhw.grip.zero 1500\nhw.grip.scale 12000\n"
    "hw.grip.min 1540 # a comment\nhw.grip.max 2480\n";

static int load_text(const char *t, hw_cal_set_t *c, char *why, size_t n) {
    return hw_cal_load(c, t, strlen(t), why, n);
}

static void test_loader(void) {
    hw_cal_set_t c;
    char why[96];
    CHECK_EQ_INT(load_text(FULL, &c, why, sizeof why), HW_OK);
    CHECK_EQ_INT(c.prof.big_endian, 1);
    CHECK_EQ_INT(c.prof.reg_goal_pos, 99);                  /* a profile key overrides */
    CHECK_EQ_INT(c.prof.reg_present, 56);                   /* an absent one keeps its default */
    CHECK_EQ_INT(c.ch[1].dir, -1);
    CHECK_EQ_INT(c.ch[HW_CH_GRIP].id, 8);
    CHECK_NEAR(c.ch[0].raw_per_unit, 600.5, 1e-12);
    CHECK_NEAR(c.grip_force_full_n, WFS_HW_GRIP_FORCE_FULL_N, 1e-12);
    CHECK_EQ_INT(c.ch[HW_CH_GRIP].raw_max, 2480);
}

/* Remove or replace the line that starts with `key` and expect HW_E_CAL naming the key. */
static void expect_cal_error(const char *key, const char *replacement, const char *words) {
    char text[2048], why[96];
    hw_cal_set_t c;
    const char *at = strstr(FULL, key);
    CHECK(at != NULL);
    if (at == NULL) return;
    const char *eol = strchr(at, '\n');
    size_t pre = (size_t)(at - FULL);
    snprintf(text, sizeof text, "%.*s%s\n%s", (int)pre, FULL, replacement, eol + 1);
    int r = load_text(text, &c, why, sizeof why);
    CHECK_EQ_INT(r, HW_E_CAL);
    if (strstr(why, words) == NULL) fprintf(stderr, "why was \"%s\", wanted \"%s\"\n", why, words);
    CHECK(strstr(why, words) != NULL);
}

static void test_loader_refuses(void) {
    /* every required key, missing */
    expect_cal_error("hw.j3.id ", "", "hw.j3.id");
    expect_cal_error("hw.j3.dir ", "", "hw.j3.dir");
    expect_cal_error("hw.j3.zero ", "", "hw.j3.zero");
    expect_cal_error("hw.j3.scale ", "", "hw.j3.scale");
    expect_cal_error("hw.j3.min ", "", "hw.j3.min");
    expect_cal_error("hw.j3.max ", "", "hw.j3.max");
    expect_cal_error("hw.grip.scale ", "", "hw.grip.scale");
    /* values that are not numbers, or out of their range */
    expect_cal_error("hw.j2.id ", "hw.j2.id abc", "hw.j2.id");
    expect_cal_error("hw.j2.id ", "hw.j2.id 0", "hw.j2.id");
    expect_cal_error("hw.j2.id ", "hw.j2.id 254", "hw.j2.id");
    expect_cal_error("hw.j2.dir ", "hw.j2.dir 2", "hw.j2.dir");
    expect_cal_error("hw.j2.scale ", "hw.j2.scale nan", "hw.j2.scale");
    expect_cal_error("hw.j2.scale ", "hw.j2.scale 0", "j2");
    expect_cal_error("hw.j2.scale ", "hw.j2.scale -5", "j2");
    expect_cal_error("hw.j2.scale ", "hw.j2.scale 12x", "hw.j2.scale");
    expect_cal_error("hw.j2.min ", "hw.j2.min 4000", "j2");     /* min == max */
    expect_cal_error("hw.j2.max ", "hw.j2.max 4096", "j2");     /* above raw_full */
    expect_cal_error("hw.j2.id ", "hw.j2.id 1", "j2");          /* id used twice */
    expect_cal_error("hw.reg.goal_pos ", "hw.reg.goal_pos 0", "hw.reg.goal_pos");
    expect_cal_error("hw.big_endian ", "hw.big_endian 2", "hw.big_endian");

    hw_cal_set_t c;
    char why[96];
    CHECK_EQ_INT(hw_cal_load(&c, NULL, 0, why, sizeof why), HW_E_CAL);
    /* nothing loaded, no defaults */
    CHECK_EQ_INT(hw_cal_load(&c, "", 0, why, sizeof why), HW_E_CAL);
    CHECK_EQ_INT(hw_cal_load(&c, FULL, strlen(FULL), NULL, 0), HW_OK); /* why is optional */
    CHECK(hw_err_name(HW_E_RANGE)[0] != '\0');
    CHECK_STR_EQ(hw_err_name(HW_OK), "ok");
}

/* The reason texts are built without the printf family (real-time-file contract): the builder
 * truncates at its capacity, always ends the text, and the whole sentences stay as they were. */
static void test_string_builder_and_reasons(void) {
    char b[24];
    hw_sb_t s;
    hw_sb_init(&s, b, sizeof b);
    hw_sb_add(&s, "j");
    hw_sb_add_int(&s, 12);
    CHECK_STR_EQ(b, "j12");
    hw_sb_init(&s, b, sizeof b);
    hw_sb_add_int(&s, 0);
    hw_sb_add(&s, "/");
    hw_sb_add_int(&s, -7);
    hw_sb_add(&s, "/");
    hw_sb_add_int(&s, -2147483647L - 1L);
    CHECK_STR_EQ(b, "0/-7/-2147483648");
    char fit[16];                                 /* one byte short of the 16 characters */
    hw_sb_init(&s, fit, sizeof fit);
    hw_sb_add(&s, "0/-7/");
    hw_sb_add_int(&s, -2147483647L - 1L);
    CHECK_STR_EQ(fit, "0/-7/-214748364");

    char small[6];
    hw_sb_init(&s, small, sizeof small);
    hw_sb_add(&s, "hello world");
    CHECK_STR_EQ(small, "hello");                 /* cut at the capacity, still ended */
    hw_sb_add(&s, "more");
    hw_sb_add_int(&s, 99);
    CHECK_STR_EQ(small, "hello");
    char one[1] = { 'x' };
    hw_sb_init(&s, one, sizeof one);
    hw_sb_add(&s, "abc");
    CHECK_EQ_INT(one[0], '\0');
    hw_sb_init(&s, NULL, 0);                      /* no buffer: every call does nothing */
    hw_sb_add(&s, "abc");
    hw_sb_add_int(&s, 5);
    hw_sb_add(&s, NULL);

    hw_cal_set_t c;
    char why[96];
    char text[2048];
    const char *at = strstr(FULL, "hw.j2.scale ");
    CHECK(at != NULL);
    if (at == NULL) return;
    const char *eol = strchr(at, '\n');
    size_t pre = (size_t)(at - FULL);
    memcpy(text, FULL, pre);
    strcpy(text + pre, eol + 1);                  /* the same text with that line removed */
    CHECK_EQ_INT(load_text(text, &c, why, sizeof why), HW_E_CAL);
    CHECK_STR_EQ(why, "hw.j2.scale is missing");
    at = strstr(FULL, "hw.j2.scale ");
    pre = (size_t)(at - FULL);
    memcpy(text, FULL, pre);
    strcpy(text + pre, "hw.j2.scale 0\n");
    strcat(text, eol + 1);
    CHECK_EQ_INT(load_text(text, &c, why, sizeof why), HW_E_CAL);
    CHECK_STR_EQ(why, "j2: scale must be a number above 0");
    char tiny[12];                                /* a long reason is cut, not overrun */
    CHECK_EQ_INT(load_text("", &c, tiny, sizeof tiny), HW_E_CAL);
    CHECK_EQ_INT((int)strlen(tiny) < (int)sizeof tiny, 1);
}

int main(void) {
    test_string_builder_and_reasons();
    test_the_example_covers_the_whole_arm();
    test_conversion_edges();
    test_command_conversion();
    test_garbage_is_refused_whole();
    test_loader();
    test_loader_refuses();
    return UT_DONE();
}
