// SOURCES: qnx/ask/request.c qnx/ask/grammar.c qnx/eyes/sockline.c
/* tests/unit/test_ask_request.c -- what wfs-ask sends and how it reads the answer (request.c).
 * The sentence is typed by a person and the reply comes from a language model on another machine:
 * neither may put a second line, a control byte or a name the server would not accept into what
 * goes over the wire, and a reply that is short, long, slow or cut must end with -1, never with a
 * half-read command list. The socket is the scripted stand-in of eyes_sock_script.h. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eyes_sock_script.h"
#include "../../qnx/ask/request.h"
#include "ut.h"

static void test_names_and_groups(void) {
    CHECK(ask_name_ok("alice", 5));
    CHECK(ask_name_ok("a", 1));
    CHECK(ask_name_ok("a_b-c9", 6));
    CHECK(!ask_name_ok("", 0));
    CHECK(!ask_name_ok("Alice", 5));                 /* upper case */
    CHECK(!ask_name_ok("1abc", 4));                  /* must start with a letter */
    CHECK(!ask_name_ok("-abc", 4));
    CHECK(!ask_name_ok("a b", 3));
    CHECK(!ask_name_ok("a\nb", 3));
    CHECK(!ask_name_ok("a/b", 3));
    char longest[WFS_ASK_NAME_MAX + 2];
    memset(longest, 'a', sizeof longest);
    CHECK(ask_name_ok(longest, WFS_ASK_NAME_MAX));
    CHECK(!ask_name_ok(longest, WFS_ASK_NAME_MAX + 1));
    CHECK(ask_name_ok("abc-def", 3));                /* only the first n bytes are looked at */

    CHECK(ask_groups_ok("users"));
    CHECK(ask_groups_ok("users,operator,wheel"));
    CHECK(!ask_groups_ok(""));
    CHECK(!ask_groups_ok(","));
    CHECK(!ask_groups_ok("users,"));                 /* a trailing comma is an empty name */
    CHECK(!ask_groups_ok(",users"));
    CHECK(!ask_groups_ok("users,,wheel"));
    CHECK(!ask_groups_ok("users wheel"));
    CHECK(!ask_groups_ok("users,Wheel"));
    char many[WFS_ASK_GROUPS_MAX * 2 + 8];
    size_t n = 0;
    for (int i = 0; i < WFS_ASK_GROUPS_MAX; i++) n += (size_t)sprintf(many + n, "%sg", i ? "," : "");
    CHECK(ask_groups_ok(many));                      /* 16 names: allowed */
    strcat(many, ",g");
    CHECK(!ask_groups_ok(many));                     /* 17: refused */
}

static void test_sentence(void) {
    CHECK(ask_sentence_ok("move the gear to order 1042"));
    CHECK(!ask_sentence_ok(""));
    CHECK(!ask_sentence_ok("two\nlines"));           /* would put a second line into the payload */
    CHECK(!ask_sentence_ok("tab\there"));
    CHECK(!ask_sentence_ok("bell\a"));
    CHECK(!ask_sentence_ok("caf\xc3\xa9"));          /* printable ASCII only */
    CHECK(!ask_sentence_ok("del\x7f"));
    char s[WFS_ASK_SENTENCE_MAX_BYTES + 1];
    memset(s, 'x', sizeof s);
    s[WFS_ASK_SENTENCE_MAX_BYTES - 1] = '\0';
    CHECK(ask_sentence_ok(s));                       /* the longest allowed */
    s[WFS_ASK_SENTENCE_MAX_BYTES - 1] = 'x';
    s[WFS_ASK_SENTENCE_MAX_BYTES] = '\0';
    CHECK(!ask_sentence_ok(s));
}

static int parse(int argc, char **argv, ask_opts_t *o) { return ask_parse_args(argc, argv, o); }

static void test_args(void) {
    ask_opts_t o;
    char *a1[] = { "wfs-ask", "move gear" };
    CHECK_EQ_INT(parse(2, a1, &o), 0);
    CHECK_STR_EQ(o.host, WFS_ASK_HOST_DEFAULT);
    CHECK_EQ_INT(o.port, WFS_ASK_PORT_DEFAULT);
    CHECK_EQ_INT(o.yes, 0);
    CHECK_STR_EQ(o.sentence, "move gear");

    char *a2[] = { "wfs-ask", "--yes", "--host", "10.1.2.3", "--coproc-port", "5000", "go" };
    CHECK_EQ_INT(parse(7, a2, &o), 0);
    CHECK_EQ_INT(o.yes, 1);
    CHECK_STR_EQ(o.host, "10.1.2.3");
    CHECK_EQ_INT(o.port, 5000);

    CHECK_EQ_INT(parse(1, a1, &o), -1);              /* no sentence */
    char *bad[][6] = {
        { "wfs-ask", "--coproc-port", "70000", "go" },     /* atoi would give 4464 */
        { "wfs-ask", "--coproc-port", "abc", "go" },       /* atoi would give 0 */
        { "wfs-ask", "--coproc-port", "0", "go" },
        { "wfs-ask", "--coproc-port", "", "go" },
        { "wfs-ask", "--coproc-port", "-1", "go" },
        { "wfs-ask", "--coproc-port", "12x", "go" },
        { "wfs-ask", "--coproc-port", "123456", "go" },
        { "wfs-ask", "--coproc-port" },                    /* value missing */
        { "wfs-ask", "--nope", "go" },
        { "wfs-ask", "one", "two" },                       /* a second sentence */
        { "wfs-ask", "bad\nsentence" },
    };
    int counts[] = { 4, 4, 4, 4, 4, 4, 4, 2, 3, 3, 2 };
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        CHECK_EQ_INT(parse(counts[i], bad[i], &o), -1);
    }
    char *top[] = { "wfs-ask", "--coproc-port", "65535", "go" };
    CHECK_EQ_INT(parse(4, top, &o), 0);
    CHECK_EQ_INT(o.port, 65535);
}

static void test_listing(void) {
    char l[64];
    size_t len = 0;
    CHECK(ask_listing_add(l, &len, sizeof l, "/world/shelf", 0));
    CHECK(ask_listing_add(l, &len, sizeof l, "/world/shelf/gear", 1));
    CHECK_EQ_INT((long long)len, (long long)strlen("/world/shelf/\n/world/shelf/gear\n"));
    CHECK(memcmp(l, "/world/shelf/\n/world/shelf/gear\n", len) == 0);
    /* Bytes the tree does not allow are not offered to the model (a newline would forge a line). */
    size_t before = len;
    CHECK(!ask_listing_add(l, &len, sizeof l, "/world/a\nb", 1));
    CHECK(!ask_listing_add(l, &len, sizeof l, "/world/a b", 1));
    CHECK(!ask_listing_add(l, &len, sizeof l, "/world/\x01", 1));
    CHECK(!ask_listing_add(l, &len, sizeof l, "/world/caf\xc3\xa9", 1));
    CHECK(!ask_listing_add(l, &len, sizeof l, "", 1));
    CHECK_EQ_INT((long long)len, (long long)before);
    /* No room: nothing is written and len does not move. */
    CHECK(!ask_listing_add(l, &len, sizeof l, "/world/a/very/long/path/that/does/not/fit", 1));
    CHECK_EQ_INT((long long)len, (long long)before);
}

static void test_build_request(void) {
    static char req[WFS_ASK_REQUEST_MAX];
    const char *listing = "/world/shelf/\n/world/shelf/gear\n";
    size_t ll = strlen(listing);
    int n = ask_build_request(req, sizeof req, "alice", "users,ops", listing, ll, "move it");
    CHECK(n > 0);
    if (n <= 0) return;
    req[n] = '\0';
    /* head: the byte count is exactly what follows the head line */
    const char *nl = strchr(req, '\n');
    CHECK(nl != NULL);
    unsigned long count = 0;
    CHECK_EQ_INT(sscanf(req, "ASK alice users,ops %lu", &count), 1);
    CHECK_EQ_INT((long long)count, (long long)(n - (int)(nl - req) - 1));
    CHECK(strcmp(nl + 1, "/world/shelf/\n/world/shelf/gear\n\nRequest: move it\n") == 0);

    CHECK_EQ_INT(ask_build_request(req, sizeof req, "Alice", "users", listing, ll, "x"), -1);
    CHECK_EQ_INT(ask_build_request(req, sizeof req, "alice", "users,", listing, ll, "x"), -1);
    CHECK_EQ_INT(ask_build_request(req, sizeof req, "alice", "users", listing, ll, "a\nb"), -1);
    CHECK_EQ_INT(ask_build_request(req, sizeof req, "alice", "users", listing, ll, ""), -1);
    char tiny[40];                                   /* head, listing and tail do not fit */
    CHECK_EQ_INT(ask_build_request(tiny, sizeof tiny, "alice", "users", listing, ll, "x"), -1);
    CHECK_EQ_INT(ask_build_request(req, sizeof req, "alice", "users", "", 0, "x") > 0, 1);
}

static char g_buf[WFS_ASK_REPLY_MAX];

static int read_script(const char *text) {
    script_net_reset();
    script_net_script(text, strlen(text));
    return ask_read_reply(7, 5000000000ULL, g_buf, sizeof g_buf);
}

static void test_read_reply(void) {
    int n = read_script("CMDS 2\nls /world/shelf/\nmv /world/shelf/gear /world/bench/\ntrailing");
    CHECK_EQ_INT(n, (int)strlen("CMDS 2\nls /world/shelf/\nmv /world/shelf/gear /world/bench/\n"));
    CHECK(memcmp(g_buf, "CMDS 2\nls /world/shelf/\nmv /world/shelf/gear /world/bench/\n", (size_t)n) == 0);
    CHECK_EQ_INT((long long)(g_net.last_deadline_ns), 5000000000LL);   /* one deadline for all lines */

    n = read_script("CANNOT no such object\nCMDS 1\nls /world/\n");
    CHECK_EQ_INT(n, (int)strlen("CANNOT no such object\n"));            /* one line, no more */

    /* The head says how many lines to wait for; it is not judged here, ask_parse_reply does. */
    n = read_script("CMDS 0\nignored");
    CHECK_EQ_INT(n, (int)strlen("CMDS 0\n"));
    n = read_script("CMDS 21\nignored");                                /* above the maximum: no lines */
    CHECK_EQ_INT(n, (int)strlen("CMDS 21\n"));
    n = read_script("CMDS 1x\nignored");
    CHECK_EQ_INT(n, (int)strlen("CMDS 1x\n"));
    n = read_script("CMDS +2\nignored");
    CHECK_EQ_INT(n, (int)strlen("CMDS +2\n"));
    n = read_script("CMDS 3\nls /a/\n");                                /* the peer stops after one */
    CHECK_EQ_INT(n, -1);
    n = read_script("");
    CHECK_EQ_INT(n, -1);
    n = read_script("CMDS 1\nls /a/");                                  /* last line has no newline */
    CHECK_EQ_INT(n, -1);

    char big[WFS_ASK_LINE_MAX + 64];                                    /* an over-long line */
    memset(big, 'a', sizeof big);
    memcpy(big, "CANNOT ", 7);
    big[sizeof big - 1] = '\n';
    script_net_reset();
    script_net_script(big, sizeof big);
    CHECK_EQ_INT(ask_read_reply(7, 5000000000ULL, g_buf, sizeof g_buf), -1);

    char small[WFS_ASK_LINE_MAX];                                       /* a buffer that is too small */
    script_net_reset();
    script_net_script("CMDS 1\nls /a/\n", 14);
    CHECK_EQ_INT(ask_read_reply(7, 5000000000ULL, small, sizeof small), -1);
}

/* End to end through the grammar: what ask_read_reply reads, ask_parse_reply accepts, and a
 * reply naming a path that is not in the listing is refused whole. */
static void test_with_grammar(void) {
    const char *listing = "/world/shelf/\n/world/shelf/gear\n/world/bench/\n";
    ask_reply_t r;
    const char *why = NULL;
    int n = read_script("CMDS 1\nmv /world/shelf/gear /world/bench/\n");
    CHECK(n > 0);
    CHECK_EQ_INT(ask_parse_reply(g_buf, (size_t)n, listing, strlen(listing), &r, &why), 0);
    CHECK_EQ_INT(r.kind, ASK_REPLY_CMDS);
    CHECK_EQ_INT(r.n, 1);
    CHECK_EQ_INT(r.cmd[0].kind, ASK_MV);
    n = read_script("CMDS 1\nmv /world/shelf/gear /etc/\n");
    CHECK(n > 0);
    CHECK(ask_parse_reply(g_buf, (size_t)n, listing, strlen(listing), &r, &why) != 0);
    n = read_script("CMDS 1\nrm /world/shelf/gear\n");
    CHECK(n > 0);
    CHECK(ask_parse_reply(g_buf, (size_t)n, listing, strlen(listing), &r, &why) != 0);
}

int main(void) {
    test_names_and_groups();
    test_sentence();
    test_args();
    test_listing();
    test_build_request();
    test_read_reply();
    test_with_grammar();
    return UT_DONE();
}
