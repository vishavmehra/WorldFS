// SOURCES: qnx/tree/tl_path.c
/* tl_path_clean and tl_path_split: the text the audit line and .history keep for a path. */
#include <errno.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/tree/tree_api.h"

static const char *clean(const char *in) {
    static char out[64];
    return tl_path_clean(in, out, sizeof out) == 0 ? out : "ERR";
}

int main(void) {
    CHECK_STR_EQ(clean("shelf/gear"), "shelf/gear");
    CHECK_STR_EQ(clean("/shelf/gear"), "shelf/gear");
    CHECK_STR_EQ(clean("orders//1042/./gear/"), "orders/1042/gear");
    CHECK_STR_EQ(clean("shelf/upper/../gear"), "shelf/gear");
    CHECK_STR_EQ(clean(""), "");
    CHECK_STR_EQ(clean("/"), "");
    CHECK_STR_EQ(clean("a/.."), "");
    CHECK_STR_EQ(clean("../shelf"), "ERR");                   /* above the root */
    CHECK_STR_EQ(clean("a/../.."), "ERR");

    char tiny[8];
    CHECK_EQ_INT(tl_path_clean("shelf/upper/gear", tiny, sizeof tiny), EINVAL);   /* does not fit */
    CHECK_STR_EQ(tiny, "");
    CHECK_EQ_INT(tl_path_clean(NULL, tiny, sizeof tiny), EINVAL);
    CHECK_EQ_INT(tl_path_clean("a", tiny, 0), EINVAL);

    char parent[32], leaf[16];
    CHECK_EQ_INT(tl_path_split("orders/1042/gear", parent, sizeof parent, leaf, sizeof leaf), 0);
    CHECK_STR_EQ(parent, "orders/1042");
    CHECK_STR_EQ(leaf, "gear");
    CHECK_EQ_INT(tl_path_split("gear", parent, sizeof parent, leaf, sizeof leaf), 0);
    CHECK_STR_EQ(parent, "");                                  /* at the top */
    CHECK_STR_EQ(leaf, "gear");
    CHECK_EQ_INT(tl_path_split("", parent, sizeof parent, leaf, sizeof leaf), EINVAL);
    CHECK_EQ_INT(tl_path_split("a/b", parent, sizeof parent, leaf, 1), EINVAL);   /* leaf too long */
    CHECK_EQ_INT(tl_path_split("aaaaaaaaaa/b", parent, 4, leaf, sizeof leaf), EINVAL);
    return UT_DONE();
}
