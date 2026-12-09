// SOURCES: qnx/tree/props_place.c qnx/tree/events.c qnx/tree/audit.c qnx/eyes/sanitize.c
/* tests/unit/test_tree_picklist.c -- .picklist (filesystem-spec 5.2): the text round-trips, every
 * malformed write is EINVAL and leaves the list alone, and a different list starts the order
 * over. */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/props_place.h"
#include "ut.h"

static int write_str(wfs_order_t *o, const char *s) {
    return props_write_picklist(o, s, strlen(s));
}

static const char *text(const wfs_order_t *o) {
    static char buf[WFS_PICKLIST_BYTES_MAX + 1];
    return props_format_picklist(o, buf, sizeof buf) < 0 ? "<error>" : buf;
}

static void test_round_trip(void) {
    wfs_order_t o;
    char buf[WFS_PICKLIST_BYTES_MAX + 1];

    props_init_order(&o);
    CHECK_EQ_INT(props_format_picklist(&o, buf, sizeof buf), 0);   /* empty file */
    CHECK_STR_EQ(buf, "");

    CHECK_EQ_INT(write_str(&o, "gear\nbracket\nsensor-box\n"), 0);
    CHECK_STR_EQ(text(&o), "gear\nbracket\nsensor-box\n");
    CHECK_EQ_INT(o.lines, 3);
    CHECK_EQ_INT(props_format_picklist(&o, buf, sizeof buf), 24);

    /* What was read can be written back unchanged. */
    CHECK_EQ_INT(props_write_picklist(&o, buf, strlen(buf)), 0);
    CHECK_STR_EQ(text(&o), "gear\nbracket\nsensor-box\n");
}

static void test_normalised(void) {
    wfs_order_t o;

    props_init_order(&o);
    CHECK_EQ_INT(write_str(&o, "gear"), 0);                   /* no final newline */
    CHECK_STR_EQ(text(&o), "gear\n");
    CHECK_EQ_INT(write_str(&o, "\ngear\n\n\nvial\n\n"), 0);    /* blank lines are skipped */
    CHECK_STR_EQ(text(&o), "gear\nvial\n");
    CHECK_EQ_INT(write_str(&o, "gear\ngear\n"), 0);           /* a repeat means two */
    CHECK_STR_EQ(text(&o), "gear\ngear\n");
    CHECK_EQ_INT(o.lines, 2);
    /* digits and one hyphen are classes */
    CHECK_EQ_INT(write_str(&o, "m3-bolt\n9\n"), 0);
    CHECK_STR_EQ(text(&o), "m3-bolt\n9\n");
}

static void test_clear(void) {
    wfs_order_t o;

    props_init_order(&o);
    CHECK_EQ_INT(write_str(&o, "gear\n"), 0);
    CHECK_EQ_INT(props_write_picklist(&o, NULL, 0), 0);       /* `: > .picklist` */
    CHECK_STR_EQ(text(&o), "");
    CHECK_EQ_INT(o.lines, 0);
    CHECK_EQ_INT(write_str(&o, "\n\n"), 0);                   /* only blank lines: also empty */
    CHECK_EQ_INT(o.lines, 0);
}

/* Each refusal is EINVAL and leaves the earlier list exactly as it was. */
static void refuse(const char *what, const char *data, size_t len) {
    wfs_order_t o;
    int rc;

    props_init_order(&o);
    write_str(&o, "gear\nvial\n");
    o.was_complete = 1;
    rc = props_write_picklist(&o, data, len);
    if (rc != EINVAL) {
        fprintf(stderr, "refusal case: %s\n", what);
    }
    CHECK_EQ_INT(rc, EINVAL);
    CHECK_STR_EQ(text(&o), "gear\nvial\n");
    CHECK_EQ_INT(o.lines, 2);
    CHECK_EQ_INT(o.was_complete, 1);
}

static void test_refusals(void) {
    char big[WFS_PICKLIST_BYTES_MAX + 8];
    char many[WFS_PICKLIST_LINES_MAX * 2 + 8];
    wfs_order_t none;

    refuse("upper case", "Gear\n", 5);
    refuse("a space inside", "ball bearing\n", 13);
    refuse("a leading space", " gear\n", 6);
    refuse("a trailing space", "gear \n", 6);
    refuse("a carriage return", "gear\r\n", 6);
    refuse("a dot", "gear.2\n", 7);
    refuse("a slash", "../etc\n", 7);
    refuse("a leading hyphen", "-gear\n", 6);
    refuse("a doubled hyphen", "a--b\n", 5);
    refuse("a high byte", "g\xc3\xa9\x61r\n", 6);
    refuse("a NUL byte", "ge\0ar\n", 6);
    refuse("a good line then a bad one", "gear\nGEAR\n", 10);

    memset(big, 'a', sizeof big);
    big[WFS_LABEL_MAX + 1] = '\n';
    refuse("one class longer than WFS_LABEL_MAX", big, WFS_LABEL_MAX + 2);
    memset(big, '\n', sizeof big);
    refuse("more bytes than the file may hold", big, WFS_PICKLIST_BYTES_MAX + 1);

    for (int i = 0; i < WFS_PICKLIST_LINES_MAX + 1; i++) {
        many[2 * i] = 'a';
        many[2 * i + 1] = '\n';
    }
    refuse("one class too many", many, 2 * (WFS_PICKLIST_LINES_MAX + 1));

    props_init_order(&none);
    CHECK_EQ_INT(props_write_picklist(&none, NULL, 3), EINVAL);   /* data NULL with a length */
    CHECK_EQ_INT(props_write_picklist(NULL, "gear\n", 5), EINVAL);
}

static void test_limits_accepted(void) {
    wfs_order_t o;
    char many[WFS_PICKLIST_LINES_MAX * 2];
    char longest[WFS_LABEL_MAX + 1];

    props_init_order(&o);
    for (int i = 0; i < WFS_PICKLIST_LINES_MAX; i++) {
        many[2 * i] = 'a';
        many[2 * i + 1] = '\n';
    }
    CHECK_EQ_INT(props_write_picklist(&o, many, sizeof many), 0);   /* exactly the most lines */
    CHECK_EQ_INT(o.lines, WFS_PICKLIST_LINES_MAX);

    memset(longest, 'z', WFS_LABEL_MAX);
    longest[WFS_LABEL_MAX] = '\n';
    CHECK_EQ_INT(props_write_picklist(&o, longest, sizeof longest), 0);  /* the longest class */
    CHECK_EQ_INT(o.len, WFS_LABEL_MAX + 1);
}

static void test_format_buffer(void) {
    wfs_order_t o;
    char small[8];
    char exact[11];

    props_init_order(&o);
    write_str(&o, "gear\nvial\n");                     /* 10 bytes */
    CHECK_EQ_INT(props_format_picklist(&o, small, sizeof small), -1);
    CHECK_EQ_INT(props_format_picklist(&o, exact, sizeof exact), 10);   /* room for the NUL */
    CHECK_EQ_INT(props_format_picklist(&o, exact, 10), -1);
    CHECK_EQ_INT(props_format_picklist(NULL, exact, sizeof exact), -1);
    CHECK_EQ_INT(props_format_picklist(&o, NULL, 10), -1);
}

/* The latch of "was complete" restarts only when the list really changes. */
static void test_latch_reset(void) {
    wfs_order_t o;

    props_init_order(&o);
    write_str(&o, "gear\n");
    o.was_complete = 1;
    o.short_sent = 1;
    CHECK_EQ_INT(write_str(&o, "gear\n"), 0);          /* same list again: nothing changes */
    CHECK_EQ_INT(o.was_complete, 1);
    CHECK_EQ_INT(o.short_sent, 1);
    CHECK_EQ_INT(write_str(&o, "gear\n\n"), 0);        /* same list, other bytes: still the same */
    CHECK_EQ_INT(o.was_complete, 1);
    CHECK_EQ_INT(write_str(&o, "gear\nvial\n"), 0);    /* a new list starts the order again */
    CHECK_EQ_INT(o.was_complete, 0);
    CHECK_EQ_INT(o.short_sent, 0);
}

int main(void) {
    test_round_trip();
    test_normalised();
    test_clear();
    test_refusals();
    test_limits_accepted();
    test_format_buffer();
    test_latch_reset();
    return UT_DONE();
}
