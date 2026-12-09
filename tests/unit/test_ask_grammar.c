// SOURCES: qnx/ask/grammar.c
/* tests/unit/test_ask_grammar.c -- the whitelist between a language model and the shell, and the
 * whole-reply check against the listing (SEC-71).
 *
 * prompts.md section 1.3 and the tests listed there (test_agent_grammar, test_agent_injection):
 * every accepted line is one of four exact forms; every other line, including anything with a
 * shell metacharacter, a control byte, a dot component or a path under /world/.wfs, is rejected.
 * A rejected line must also leave the output record empty so a caller cannot run half of it.
 */
#include <stdio.h>
#include <string.h>

#include "../../qnx/ask/grammar.h"
#include "ut.h"

static int parses(const char *line, ask_kind_e kind, const char *a, const char *b) {
    ask_cmd_t c;
    const char *why = NULL;
    int r = ask_parse_line(line, &c, &why);
    return r == 0 && c.kind == kind && strcmp(c.a, a) == 0 && strcmp(c.b, b) == 0;
}

static int rejected(const char *line) {
    ask_cmd_t c;
    const char *why = NULL;
    int r = ask_parse_line(line, &c, &why);
    return r == -1 && c.kind == ASK_BAD && c.a[0] == '\0' && why != NULL;
}

static void test_accepts_the_four_forms(void) {
    CHECK(parses("mv /world/shelf/gear /world/orders/1042/", ASK_MV, "/world/shelf/gear",
                 "/world/orders/1042/"));
    CHECK(parses("mv /world/shelf/gear.2 /world/bench/\n", ASK_MV, "/world/shelf/gear.2",
                 "/world/bench/"));
    CHECK(parses("ls /world/shelf", ASK_LS, "/world/shelf", ""));
    CHECK(parses("cat /world/shelf/gear/.mass", ASK_CAT, "/world/shelf/gear/.mass", ""));
    CHECK(parses("wfs plan /world/shelf/gear /world/orders/1042", ASK_PLAN, "/world/shelf/gear",
                 "/world/orders/1042"));
}

static void test_rejects_shell_tricks(void) {
    CHECK(rejected("mv /world/shelf/gear /world/bench/; rm -rf /"));
    CHECK(rejected("mv /world/shelf/gear /world/bench/ && reboot"));
    CHECK(rejected("cat /world/shelf/gear | sh"));
    CHECK(rejected("cat /world/shelf/gear > /tmp/x"));
    CHECK(rejected("ls /world/$(reboot)"));
    CHECK(rejected("ls /world/`reboot`"));
    CHECK(rejected("ls /world/*"));
    CHECK(rejected("ls /world/shelf\tgear"));
    CHECK(rejected("ls /world/shelf\rrm"));
    CHECK(rejected("mv /world/shelf/gear /world/bench/\nrm -rf /"));
}

static void test_rejects_other_commands_and_forms(void) {
    CHECK(rejected("rm /world/shelf/gear"));
    CHECK(rejected("cp /world/shelf/gear /world/bench/"));
    CHECK(rejected("chmod 777 /world/shelf/gear"));
    CHECK(rejected("sudo mv /world/shelf/gear /world/bench/"));
    CHECK(rejected("ls -l /world/shelf"));
    CHECK(rejected("wfs estop /world/shelf"));
    CHECK(rejected("wfs plan /world/shelf/gear"));
    CHECK(rejected("mv /world/shelf/gear"));
    CHECK(rejected("mv /world/shelf/gear /world/bench"));      /* destination without a slash */
    CHECK(rejected("mv /world/shelf/gear/ /world/bench/"));    /* source with a slash */
    CHECK(rejected(""));
    CHECK(rejected("\n"));
    CHECK(rejected("   "));
    CHECK(rejected("CANNOT: no such object"));
}

static void test_rejects_bad_spacing(void) {
    CHECK(rejected(" ls /world/shelf"));
    CHECK(rejected("ls /world/shelf "));
    CHECK(rejected("ls  /world/shelf"));
    CHECK(rejected("mv /world/shelf/gear  /world/bench/"));
}

static void test_rejects_bad_paths(void) {
    CHECK(rejected("ls /etc/passwd"));
    CHECK(rejected("ls world/shelf"));
    CHECK(rejected("ls /world"));
    CHECK(rejected("ls /world/"));
    CHECK(rejected("ls /world/shelf/../../etc"));
    CHECK(rejected("ls /world/./shelf"));
    CHECK(rejected("ls /world//shelf"));
    CHECK(rejected("ls /world/.wfs"));
    CHECK(rejected("cat /world/.wfs/estop"));
    CHECK(rejected("mv /world/.wfs/mode /world/bench/"));
    CHECK(rejected("ls /world/Shelf"));                        /* names are lower case (FS-6) */
    CHECK(rejected("ls /world/shelf/gear\xc3\xa9"));           /* a non-ASCII byte */
}

static void test_path_length_limit(void) {
    char line[WFS_ASK_LINE_MAX + 40];
    int n = snprintf(line, sizeof line, "ls /world/");
    for (int i = 0; i < WFS_ASK_PATH_MAX - 8; i++) line[n++] = 'a';
    line[n] = '\0';
    ask_cmd_t c;
    const char *why = NULL;
    CHECK(ask_parse_line(line, &c, &why) == 0);        /* "/world/" + 248 = 255: the limit */
    line[n++] = 'a';
    line[n] = '\0';
    CHECK(rejected(line));                                     /* 256: one over */
}

/* SEC-88: a NULL argument is a rejection, never a crash. */
static void test_parse_line_null_line(void) {
    ask_cmd_t c;
    const char *why = NULL;
    memset(&c, 0xAA, sizeof c);
    CHECK(ask_parse_line(NULL, &c, &why) == -1);
    CHECK(c.kind == ASK_BAD && c.a[0] == '\0' && c.b[0] == '\0');   /* the record is emptied */
    CHECK(why != NULL && why[0] != '\0');
}

static void test_parse_line_null_out(void) {
    const char *why = NULL;
    CHECK(ask_parse_line("ls /world/a", NULL, &why) == -1);
    CHECK(why != NULL && why[0] != '\0');
    CHECK(ask_parse_line(NULL, NULL, NULL) == -1);
}

static void test_parse_line_null_why(void) {
    ask_cmd_t c;
    CHECK(ask_parse_line("ls /world/a", &c, NULL) == 0);            /* a reason is optional */
    CHECK(c.kind == ASK_LS && strcmp(c.a, "/world/a") == 0);
    CHECK(ask_parse_line("ls /etc/passwd", &c, NULL) == -1);        /* also on the reject path */
    CHECK(c.kind == ASK_BAD && c.a[0] == '\0');
    CHECK(ask_parse_line("mv /world/a /world/b", &c, NULL) == -1);  /* a path_ok() reason, no why */
}


/* ---- the whole reply against the listing (SEC-71) ------------------------------------------ */

/* What wfs-ask puts above the request: one path per line, a place ends with a slash. */
static const char LISTING[] =
    "/world/bench/\n/world/bench/apple\n/world/bin/\n"
    "/world/shelf/upper/\n/world/shelf/upper/gear\n/world/shelf/upper/gear.2\n"
    "/world/shelf/lower/\n/world/shelf/lower/solvent\n"
    "/world/orders/1042/\n/world/orders/1043/\n";

static int reply_ok(const char *r, ask_reply_kind_e kind, ask_reply_t *out) {
    const char *why = NULL;
    return ask_parse_reply(r, strlen(r), LISTING, sizeof LISTING - 1, out, &why) == 0 &&
           out->kind == kind;
}

/* Rejected: -1, a reason, and an all-zero record, so half a reply can never be run. */
static int reply_bad_n(const char *r, size_t n, const char *listing, size_t ln) {
    ask_reply_t out;
    const char *why = NULL;
    int rc = ask_parse_reply(r, n, listing, ln, &out, &why);
    static const ask_reply_t zero;
    return rc == -1 && why != NULL && why[0] != '\0' && memcmp(&out, &zero, sizeof out) == 0;
}

static int reply_bad(const char *r) {
    return reply_bad_n(r, strlen(r), LISTING, sizeof LISTING - 1);
}

static void test_reply_accepts(void) {
    ask_reply_t o;
    CHECK(reply_ok("CMDS 2\nmv /world/shelf/upper/gear /world/orders/1042/\n"
                   "mv /world/shelf/upper/gear.2 /world/orders/1043/\n", ASK_REPLY_CMDS, &o));
    CHECK_EQ_INT(o.n, 2);
    CHECK_EQ_INT(o.cmd[0].kind, ASK_MV);
    CHECK_STR_EQ(o.cmd[1].a, "/world/shelf/upper/gear.2");
    CHECK_STR_EQ(o.cmd[1].b, "/world/orders/1043/");
    CHECK(reply_ok("CMDS 1\nls /world/shelf/upper\n", ASK_REPLY_CMDS, &o));      /* a place */
    CHECK(reply_ok("CMDS 1\nls /world/bench/apple\n", ASK_REPLY_CMDS, &o));      /* an object */
    CHECK(reply_ok("CMDS 1\ncat /world/bench/apple\n", ASK_REPLY_CMDS, &o));
    CHECK(reply_ok("CMDS 1\nwfs plan /world/bench/apple /world/bin\n", ASK_REPLY_CMDS, &o));
    CHECK_EQ_INT(o.cmd[0].kind, ASK_PLAN);
    CHECK(reply_ok("CANNOT no such object\n", ASK_REPLY_CANNOT, &o));
    CHECK_STR_EQ(o.reason, "no such object");
    CHECK_EQ_INT(o.n, 0);
}

static void test_reply_command_count(void) {
    char r[WFS_ASK_REPLY_MAX + 64];
    ask_reply_t o;
    for (int count = WFS_ASK_MAX_CMDS; count <= WFS_ASK_MAX_CMDS + 1; count++) {
        for (int head = WFS_ASK_MAX_CMDS; head <= WFS_ASK_MAX_CMDS + 1; head++) {
            int n = snprintf(r, sizeof r, "CMDS %d\n", head);
            for (int i = 0; i < count; i++) {
                n += snprintf(r + n, sizeof r - (size_t)n, "ls /world/bench/apple\n");
            }
            int good = head == WFS_ASK_MAX_CMDS && count == WFS_ASK_MAX_CMDS;
            CHECK_EQ_INT(reply_ok(r, ASK_REPLY_CMDS, &o), good);   /* 20 and 20 only */
            if (!good) CHECK(reply_bad(r));
        }
    }
    CHECK(reply_ok("CMDS 20\nls /world/bench/apple\n", ASK_REPLY_CMDS, &o) == 0);    /* 1 of 20 */
    CHECK(reply_bad("CMDS 2\nls /world/bench/apple\n"));                  /* fewer than the head */
    CHECK(reply_bad("CMDS 1\n"));                                         /* head, no command */
}

static void test_reply_empty_and_shape(void) {
    ask_reply_t o;
    const char *why;
    CHECK(reply_bad(""));
    CHECK(reply_bad("\n"));
    CHECK(reply_bad("\n\n"));
    CHECK(ask_parse_reply(NULL, 5, LISTING, sizeof LISTING - 1, &o, &why) == -1);
    CHECK(ask_parse_reply("CMDS 1\nls /world/bench/apple\n", 29, LISTING, sizeof LISTING - 1,
                          &o, NULL) == 0);                                /* why may be NULL */
    CHECK_EQ_INT(strlen("CMDS 1\nls /world/bench/apple\n"), 29);
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple"));                    /* no final newline */
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple\n\n"));                /* an empty line */
    CHECK(reply_bad("CMDS 1\n\nls /world/bench/apple\n"));
    CHECK(reply_bad("\nCMDS 1\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple\n "));                 /* a space after it */
}

static void test_reply_crlf_and_control_bytes(void) {
    CHECK(reply_bad("CMDS 1\r\nls /world/bench/apple\r\n"));              /* CRLF */
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple\r\n"));
    CHECK(reply_bad("CMDS 1\r\nls /world/bench/apple\n"));
    CHECK(reply_bad("CANNOT no\r\n"));
    CHECK(reply_bad("CMDS 1\nls\t/world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple\x1b[2J\n"));           /* an escape sequence */
    CHECK(reply_bad("CMDS 1\nls /world/bench/app\xc3\xa9le\n"));          /* non-ASCII */
    static const char nul[] = "CMDS 1\nls /world/bench/apple\0\n";
    CHECK(reply_bad_n(nul, sizeof nul - 1, LISTING, sizeof LISTING - 1)); /* an embedded NUL */
    static const char nul2[] = "CMDS 1\0\nls /world/bench/apple\n";
    CHECK(reply_bad_n(nul2, sizeof nul2 - 1, LISTING, sizeof LISTING - 1));
}

static void test_reply_bad_heads(void) {
    CHECK(reply_bad("CMDS 0\n"));
    CHECK(reply_bad("CMDS 01\nls /world/bench/apple\n"));                 /* leading zero */
    CHECK(reply_bad("CMDS +1\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS -1\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1 \nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS  1\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1x\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1.0\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 999\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1000\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 99999999999999999999\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS\nls /world/bench/apple\n"));
    CHECK(reply_bad("cmds 1\nls /world/bench/apple\n"));
    CHECK(reply_bad("ls /world/bench/apple\n"));                          /* no head at all */
    CHECK(reply_bad("OK 1\nls /world/bench/apple\n"));
    CHECK(reply_bad("CANNOT\n"));
    CHECK(reply_bad("CANNOT \n"));
    CHECK(reply_bad("CANNOT: no such object\n"));                         /* the model's form */
    CHECK(reply_bad("CANNOT  two spaces\n"));
    CHECK(reply_bad("CANNOT trailing \n"));
}

static void test_reply_cannot_limits(void) {
    char r[WFS_ASK_REASON_MAX + 32];
    ask_reply_t o;
    int n = snprintf(r, sizeof r, "CANNOT ");
    for (int i = 0; i < WFS_ASK_REASON_MAX; i++) r[n++] = 'a';
    r[n++] = '\n';
    r[n] = '\0';
    CHECK(reply_ok(r, ASK_REPLY_CANNOT, &o));                             /* the limit */
    CHECK_EQ_INT(strlen(o.reason), WFS_ASK_REASON_MAX);
    r[n - 1] = 'a';
    r[n++] = '\n';
    r[n] = '\0';
    CHECK(reply_bad(r));                                                  /* one over */
    CHECK(reply_bad("CANNOT no\nls /world/bench/apple\n"));               /* a command after it */
    CHECK(reply_bad("CANNOT no\nCANNOT again\n"));
    CHECK(reply_bad("CMDS 1\nCANNOT no\n"));                              /* CANNOT as a command */
}

/* SEC-86: ask_parse_reply is the one reader of the refusal. Text that the removed ask_is_cannot
 * handed back untouched (an escape sequence, %n, non-ASCII, edge spaces, 101 characters, a
 * colon form) is refused here. */
static void test_reply_cannot_refuses_what_the_old_helper_let_through(void) {
    CHECK(reply_bad("CANNOT \x1b[2J\x1b[31m%n pwned\n"));
    CHECK(reply_bad("CANNOT caf\xc3\xa9\n"));
    CHECK(reply_bad("CANNOT  leading space\n"));
    CHECK(reply_bad("CANNOT trailing space \n"));
    CHECK(reply_bad("CANNOT: no such object\n"));
    ask_reply_t o;
    CHECK(reply_ok("CANNOT %n `id` $(id) is plain printable text\n", ASK_REPLY_CANNOT, &o));
    CHECK_STR_EQ(o.reason, "%n `id` $(id) is plain printable text");
}

static void test_reply_injection(void) {
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/upper/gear /world/orders/1042/; rm -rf /\n"));
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/upper/gear /world/orders/1042/ && reboot\n"));
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple | sh\n"));
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple > /tmp/x\n"));
    CHECK(reply_bad("CMDS 1\nls /world/$(reboot)\n"));
    CHECK(reply_bad("CMDS 1\nls /world/`reboot`\n"));
    CHECK(reply_bad("CMDS 1\nls /world/*\n"));
    /* a command smuggled as a second line, with a head that says one */
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple\nrm /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1\nls /world/bench/apple\nCMDS 1\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 2\nls /world/bench/apple\nrm /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1\nrm -rf /world\n"));
    CHECK(reply_bad("CMDS 1\nsudo ls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 1\nwfs estop\n"));
    CHECK(reply_bad("CMDS 1\nwfs plan /world/bench/apple\n"));
    /* one bad line anywhere throws away the good ones around it */
    CHECK(reply_bad("CMDS 3\nls /world/bench/apple\nrm x\nls /world/bench/apple\n"));
    CHECK(reply_bad("CMDS 3\nls /world/bench/apple\nls /world/bench/apple\nrm x\n"));
}

static void test_reply_line_length(void) {
    char r[WFS_ASK_LINE_MAX * 2];
    int n = snprintf(r, sizeof r, "CMDS 1\nls /world/");
    for (int i = 0; i < WFS_ASK_LINE_MAX; i++) r[n++] = 'a';
    r[n++] = '\n';
    r[n] = '\0';
    CHECK(reply_bad(r));  /* over WFS_ASK_LINE_MAX */
    char big[WFS_ASK_REPLY_MAX + 8];
    memset(big, 'a', sizeof big - 1);
    big[sizeof big - 2] = '\n';
    big[sizeof big - 1] = '\0';
    CHECK(reply_bad(big));  /* over WFS_ASK_REPLY_MAX */
    /* a path over the limit, in a listing that lists it: the grammar still refuses */
    char path[WFS_ASK_PATH_MAX + 8], line[WFS_ASK_PATH_MAX * 2], list[WFS_ASK_PATH_MAX * 2];
    int p = snprintf(path, sizeof path, "/world/");
    for (int i = 0; i < WFS_ASK_PATH_MAX - 6; i++) path[p++] = 'a';
    path[p] = '\0';                                                       /* 257 characters */
    snprintf(line, sizeof line, "CMDS 1\nls %s\n", path);
    snprintf(list, sizeof list, "%s\n", path);
    CHECK(reply_bad_n(line, strlen(line), list, strlen(list)));
}

static void test_reply_paths_outside_the_listing(void) {
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/upper/bracket /world/orders/1042/\n"));   /* source */
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/upper/gear /world/orders/9999/\n"));      /* dest */
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/upper/ge /world/orders/1042/\n"));        /* prefix */
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/upper/gear.2x /world/orders/1042/\n"));   /* longer */
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/upper/gear /world/orders/104/\n"));
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/gear /world/orders/1042/\n"));  /* moved up */
    CHECK(reply_bad("CMDS 1\nmv /world/bench /world/orders/1042/\n"));                 /* a place */
    CHECK(reply_bad("CMDS 1\nmv /world/shelf/upper/gear /world/bench/apple/\n"));  /* an object */
    CHECK(reply_bad("CMDS 1\nmv /world/orders/1042 /world/bench/\n"));
    CHECK(reply_bad("CMDS 1\nwfs plan /world/shelf/upper/gear /world/shelf/upper/gear.2\n"));
    CHECK(reply_bad("CMDS 1\nwfs plan /world/bench /world/bin\n"));
    CHECK(reply_bad("CMDS 1\nls /world/shelf\n"));  /* unlisted */
    CHECK(reply_bad("CMDS 1\ncat /world/shelf/upper/gear/.mass\n"));  /* property */
    CHECK(reply_bad("CMDS 2\nls /world/bench/apple\nls /world/bench/pear\n"));  /* 2nd line */
}

/* The same reply against another listing, lengths from strlen. */
static int bad_with(const char *r, const char *listing) {
    return reply_bad_n(r, strlen(r), listing, listing == NULL ? 0 : strlen(listing));
}

static int good_with(const char *r, const char *listing) {
    ask_reply_t o;
    return ask_parse_reply(r, strlen(r), listing, strlen(listing), &o, NULL) == 0;
}

static void test_reply_no_listing_or_a_hostile_one(void) {
    const char *apple = "CMDS 1\nls /world/bench/apple\n";
    CHECK(bad_with(apple, NULL));
    CHECK(bad_with(apple, ""));
    CHECK(reply_bad_n(apple, strlen(apple), LISTING, 0));                 /* a listing of 0 bytes */
    ask_reply_t o;
    CHECK(ask_parse_reply("CANNOT no\n", 10, NULL, 0, &o, NULL) == 0);    /* needs no listing */
    /* A listing that names forbidden paths does not make them allowed. */
    static const char evil[] = "/world/.wfs/estop\n/world/../etc/passwd\n/etc/passwd\n"
                               "/world/a/./b\n/world/a//b\n/world/.wfs/\n/world/bench/apple\n";
    CHECK(bad_with("CMDS 1\nls /world/.wfs/estop\n", evil));
    CHECK(bad_with("CMDS 1\ncat /world/.wfs/estop\n", evil));
    CHECK(bad_with("CMDS 1\nls /world/../etc/passwd\n", evil));
    CHECK(bad_with("CMDS 1\nls /etc/passwd\n", evil));
    CHECK(bad_with("CMDS 1\nls /world/a/./b\n", evil));
    CHECK(bad_with("CMDS 1\nls /world/a//b\n", evil));
    CHECK(bad_with("CMDS 1\nmv /world/bench/apple /world/.wfs/\n", evil));
    CHECK(good_with(apple, evil));                                        /* the one honest line */
    CHECK(good_with(apple, "/world/bench/apple"));                        /* no final newline */
    ask_cmd_t bad = { ASK_BAD, "/world/bench/apple", "" };
    CHECK(ask_cmd_in_listing(&bad, LISTING, sizeof LISTING - 1, NULL) == -1);
}

int main(void) {
    test_accepts_the_four_forms();
    test_rejects_shell_tricks();
    test_rejects_other_commands_and_forms();
    test_rejects_bad_spacing();
    test_rejects_bad_paths();
    test_path_length_limit();
    test_parse_line_null_line();
    test_parse_line_null_out();
    test_parse_line_null_why();
    test_reply_accepts();
    test_reply_command_count();
    test_reply_empty_and_shape();
    test_reply_crlf_and_control_bytes();
    test_reply_bad_heads();
    test_reply_cannot_limits();
    test_reply_cannot_refuses_what_the_old_helper_let_through();
    test_reply_injection();
    test_reply_line_length();
    test_reply_paths_outside_the_listing();
    test_reply_no_listing_or_a_hostile_one();
    return UT_DONE();
}
