// SOURCES: qnx/common/conf.c
/* tests/unit/test_conf_buffer.c -- the "key value" settings reader: the docs' own worldfs.conf,
 * comments, white space, "key = value", duplicates, bad lines, small buffers, integers, files. */
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "../../qnx/common/conf.h"
#include "ut.h"

/* docs/env.template.md 4.1, as written there. */
static const char DOCS_CONF[] =
    "# /etc/worldfs.conf -- run-time settings. No secrets here, ever.\n"
    "mount            /world\n"
    "arm_device       /dev/arm0\n"
    "start_mode       observe\n"
    "start_estop      1\n"
    "host_addr        10.0.2.2\n"
    "plant_cmd_port   47001\n"
    "plant_state_port 47002\n"
    "camera_port      47003\n"
    "coproc_port      47004\n"
    "state_dir        /var/worldfs\n"
    "rules_file       /var/worldfs/rules\n"
    "names_file       /var/worldfs/names\n"
    "audit_file       /var/worldfs/audit.log\n"
    "places_file      /etc/worldfs.places\n";

static int get(const char *text, const char *key, char *out, size_t n) {
    return conf_get(text, strlen(text), key, out, n);
}

static void expect(const char *text, const char *key, const char *want) {
    char out[64];
    CHECK_EQ_INT(get(text, key, out, sizeof out), CONF_OK);
    CHECK_STR_EQ(out, want);
}

static void test_docs_file(void) {
    long v = 0;

    expect(DOCS_CONF, "mount", "/world");
    expect(DOCS_CONF, "arm_device", "/dev/arm0");
    expect(DOCS_CONF, "start_mode", "observe");
    expect(DOCS_CONF, "host_addr", "10.0.2.2");
    expect(DOCS_CONF, "plant_state_port", "47002");
    expect(DOCS_CONF, "names_file", "/var/worldfs/names");
    expect(DOCS_CONF, "places_file", "/etc/worldfs.places");
    CHECK_EQ_INT(conf_get_int(DOCS_CONF, sizeof DOCS_CONF - 1, "plant_cmd_port", &v), CONF_OK);
    CHECK_EQ_INT(v, 47001);
    CHECK_EQ_INT(conf_get_int(DOCS_CONF, sizeof DOCS_CONF - 1, "start_estop", &v), CONF_OK);
    CHECK_EQ_INT(v, 1);
}

static void test_missing_and_prefixes(void) {
    char out[64];

    CHECK_EQ_INT(get(DOCS_CONF, "nothing", out, sizeof out), CONF_NOKEY);
    CHECK_STR_EQ(out, "");
    CHECK_EQ_INT(get(DOCS_CONF, "moun", out, sizeof out), CONF_NOKEY);       /* prefix of a key */
    CHECK_EQ_INT(get(DOCS_CONF, "mountx", out, sizeof out), CONF_NOKEY);     /* longer than one */
    CHECK_EQ_INT(get(DOCS_CONF, "Mount", out, sizeof out), CONF_NOKEY);      /* case matters */
    CHECK_EQ_INT(get(DOCS_CONF, "/world", out, sizeof out), CONF_NOKEY);     /* a value is no key */
    CHECK_EQ_INT(get(DOCS_CONF, "", out, sizeof out), CONF_NOKEY);
    CHECK_EQ_INT(get("", "mount", out, sizeof out), CONF_NOKEY);
    CHECK_EQ_INT(conf_get("", 0, "mount", out, sizeof out), CONF_NOKEY);
}

static void test_white_space_and_equals(void) {
    expect("a 1\n", "a", "1");
    expect("a\t\t1\n", "a", "1");
    expect("   a    1   \n", "a", "1");                  /* indented key, trailing blanks */
    expect("a = 1\n", "a", "1");
    expect("a=1\n", "a", "1");
    expect("a =1\n", "a", "1");
    expect("a= 1\n", "a", "1");
    expect("a\t=\t1\n", "a", "1");
    expect("a 1\r\nb 2\r\n", "a", "1");                 /* CRLF */
    expect("a 1\r\nb 2\r\n", "b", "2");
    expect("a 1", "a", "1");                            /* no final newline */
    expect("a /dir with spaces/x\n", "a", "/dir with spaces/x");
    expect("a   two  words  \n", "a", "two  words");
    expect("a = = 1\n", "a", "= 1");                    /* only the first '=' is a separator */
    expect("k-1.x_y 5\n", "k-1.x_y", "5");
    expect("\n\n\na 1\n\n", "a", "1");
}

static void test_comments(void) {
    expect("# a 9\na 1\n", "a", "1");
    expect("   # a 9\na 1\n", "a", "1");
    expect("a 1 # note\n", "a", "1");
    expect("a 1\t#note\n", "a", "1");
    expect("a 1#2\n", "a", "1#2");                      /* '#' inside a word is data */
    expect("a #1\n", "a", "");                          /* a comment where the value would be */
    expect("a 1 # one # two\n", "a", "1");
    expect("a=1# x\n", "a", "1# x");
    expect("a = # x\nb 2\n", "a", "");
    expect("a url#frag more\n", "a", "url#frag more");
}

static void test_empty_value(void) {
    char out[8];
    long v = 7;

    expect("a\n", "a", "");
    expect("a   \n", "a", "");
    expect("a =\n", "a", "");
    CHECK_EQ_INT(conf_get_int("a\n", 2, "a", &v), CONF_E_SYNTAX);
    CHECK_EQ_INT(v, 7);                                 /* out untouched on an error */
    CHECK_EQ_INT(get("a\n", "a", out, sizeof out), CONF_OK);
}

static void test_first_wins(void) {
    expect("a 1\na 2\n", "a", "1");
    expect("# a 0\na 1\na 2\n", "a", "1");
    expect("b 1\na 2\nb 3\n", "b", "1");
    expect("a bad/line\n", "a", "bad/line");
}

static void test_bad_lines_skipped(void) {
    char out[16];

    expect("a/b 1\na 2\n", "a", "2");                   /* junk right after the key */
    expect("= 5\na 2\n", "a", "2");                     /* no key */
    expect("a;b 1\na 2\n", "a", "2");
    expect("\"a\" 1\na 2\n", "a", "2");
    CHECK_EQ_INT(get("a/b 1\n", "a", out, sizeof out), CONF_NOKEY);
    CHECK_EQ_INT(get("a/b 1\n", "a/b", out, sizeof out), CONF_NOKEY);
    CHECK_EQ_INT(get("mount/world\n", "mount", out, sizeof out), CONF_NOKEY);
    CHECK_EQ_INT(get(" \t \n \n", "a", out, sizeof out), CONF_NOKEY);
}

static void test_nul_inside_a_line(void) {
    static const char t[] = "a 1\0evil\nb 2\n";         /* a NUL in the first line */
    char out[16];

    CHECK_EQ_INT(conf_get(t, sizeof t - 1, "a", out, sizeof out), CONF_NOKEY);
    CHECK_EQ_INT(conf_get(t, sizeof t - 1, "b", out, sizeof out), CONF_OK);
    CHECK_STR_EQ(out, "2");
}

static void test_length_is_respected(void) {
    char out[16];
    const char t[] = "a 12345\nb 6\n";

    CHECK_EQ_INT(conf_get(t, 5, "a", out, sizeof out), CONF_OK);     /* cut mid-value */
    CHECK_STR_EQ(out, "123");
    CHECK_EQ_INT(conf_get(t, 3, "a", out, sizeof out), CONF_OK);
    CHECK_STR_EQ(out, "1");
    CHECK_EQ_INT(conf_get(t, 2, "a", out, sizeof out), CONF_OK);
    CHECK_STR_EQ(out, "");
    CHECK_EQ_INT(conf_get(t, 8, "b", out, sizeof out), CONF_NOKEY);  /* 'b' not in range */
    CHECK_EQ_INT(conf_get(t, 0, "a", out, sizeof out), CONF_NOKEY);
}

static void test_small_out_buffer(void) {
    char out[16];

    memset(out, 'x', sizeof out);
    CHECK_EQ_INT(get("a 123456\n", "a", out, 8), CONF_OK);           /* 6 + NUL fits in 8 */
    CHECK_STR_EQ(out, "123456");
    CHECK_EQ_INT(get("a 123456\n", "a", out, 7), CONF_OK);           /* exactly 7 */
    CHECK_STR_EQ(out, "123456");
    memset(out, 'x', sizeof out);
    CHECK_EQ_INT(get("a 123456\n", "a", out, 6), CONF_E_SIZE);       /* needs 7 */
    CHECK_STR_EQ(out, "");
    CHECK_EQ_INT(get("a 123456\n", "a", out, 1), CONF_E_SIZE);
    CHECK_STR_EQ(out, "");
    CHECK_EQ_INT(get("a\n", "a", out, 1), CONF_OK);                  /* "" fits in 1 */
    CHECK_STR_EQ(out, "");
}

static void test_bad_arguments(void) {
    char out[8] = "keep";

    CHECK_EQ_INT(conf_get(NULL, 3, "a", out, sizeof out), CONF_E_ARG);
    CHECK_EQ_INT(conf_get("a 1", 3, NULL, out, sizeof out), CONF_E_ARG);
    CHECK_EQ_INT(conf_get("a 1", 3, "a", NULL, sizeof out), CONF_E_ARG);
    CHECK_EQ_INT(conf_get("a 1", 3, "a", out, 0), CONF_E_ARG);
    CHECK_STR_EQ(out, "keep");
    CHECK_EQ_INT(conf_get_int("a 1", 3, "a", NULL), CONF_E_ARG);
}

static void test_long_lines(void) {
    static char big[10000 + 64];
    static char out[64];
    size_t n = 0;

    n += (size_t)snprintf(big + n, sizeof big - n, "a ");
    memset(big + n, '7', 9000);
    n += 9000;
    n += (size_t)snprintf(big + n, sizeof big - n, "\nb 5\n");
    CHECK_EQ_INT(conf_get(big, n, "a", out, sizeof out), CONF_E_SIZE);
    CHECK_EQ_INT(conf_get(big, n, "b", out, sizeof out), CONF_OK);
    CHECK_STR_EQ(out, "5");
}

static void int_case(const char *value, int want_rc, long want) {
    char text[96];
    long v = -12345;

    snprintf(text, sizeof text, "n %s\n", value);
    CHECK_EQ_INT(conf_get_int(text, strlen(text), "n", &v), want_rc);
    CHECK_EQ_INT(v, want_rc == CONF_OK ? want : -12345);
}

static void test_ints(void) {
    char big[64];

    int_case("0", CONF_OK, 0);
    int_case("7", CONF_OK, 7);
    int_case("-7", CONF_OK, -7);
    int_case("+7", CONF_OK, 7);
    int_case("007", CONF_OK, 7);
    int_case("47004", CONF_OK, 47004);
    int_case("2147483647", CONF_OK, 2147483647L);
    int_case("12abc", CONF_E_SYNTAX, 0);
    int_case("abc", CONF_E_SYNTAX, 0);
    int_case("1 2", CONF_E_SYNTAX, 0);
    int_case("0x10", CONF_E_SYNTAX, 0);
    int_case("1.5", CONF_E_SYNTAX, 0);
    int_case("-", CONF_E_SYNTAX, 0);
    int_case("+", CONF_E_SYNTAX, 0);
    int_case("--1", CONF_E_SYNTAX, 0);
    int_case("", CONF_E_SYNTAX, 0);
    int_case("99999999999999999999999999999999", CONF_E_SYNTAX, 0);
    int_case("000000000000000000000000000000000000000000000001", CONF_E_SYNTAX, 0); /* 48 chars */

    snprintf(big, sizeof big, "%ld", LONG_MAX);
    int_case(big, CONF_OK, LONG_MAX);
    snprintf(big, sizeof big, "%ld", LONG_MIN);
    int_case(big, CONF_OK, LONG_MIN);
    snprintf(big, sizeof big, "%lu", (unsigned long)LONG_MAX + 1ul);
    int_case(big, CONF_E_SYNTAX, 0);
    snprintf(big, sizeof big, "-%lu", (unsigned long)LONG_MAX + 2ul);
    int_case(big, CONF_E_SYNTAX, 0);
    snprintf(big, sizeof big, "%lu", ULONG_MAX);
    int_case(big, CONF_E_SYNTAX, 0);

    long v = 3;
    CHECK_EQ_INT(conf_get_int("a 1\n", 4, "zzz", &v), CONF_NOKEY);
    CHECK_EQ_INT(v, 3);
}

static void test_read_file(void) {
    const char *path = "build/host/test_conf_buffer.conf";
    static char buf[4096];
    char out[64];
    FILE *f = fopen(path, "wb");

    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    fputs(DOCS_CONF, f);
    fclose(f);

    long n = conf_read_file(path, buf, sizeof buf);
    CHECK_EQ_INT(n, (long)strlen(DOCS_CONF));
    CHECK_EQ_INT(conf_get(buf, (size_t)n, "mount", out, sizeof out), CONF_OK);
    CHECK_STR_EQ(out, "/world");
    CHECK_EQ_INT(conf_read_file(path, buf, strlen(DOCS_CONF)), (long)strlen(DOCS_CONF)); /* exact */
    CHECK_EQ_INT(conf_read_file(path, buf, strlen(DOCS_CONF) - 1), -1);        /* 1 short */
    CHECK_EQ_INT(conf_read_file("build/host/no_such_file.conf", buf, sizeof buf), -1);
    CHECK_EQ_INT(conf_read_file(NULL, buf, sizeof buf), -1);
    CHECK_EQ_INT(conf_read_file(path, NULL, sizeof buf), -1);
    CHECK_EQ_INT(conf_read_file(path, buf, 0), -1);
    remove(path);
}

int main(void) {
    test_docs_file();
    test_missing_and_prefixes();
    test_white_space_and_equals();
    test_comments();
    test_empty_value();
    test_first_wins();
    test_bad_lines_skipped();
    test_nul_inside_a_line();
    test_length_is_respected();
    test_small_out_buffer();
    test_bad_arguments();
    test_long_lines();
    test_ints();
    test_read_file();
    return UT_DONE();
}
