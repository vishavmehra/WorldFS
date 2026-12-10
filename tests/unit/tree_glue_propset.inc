#include "../../qnx/tree/props_set.h"

/* ---- .class, .mass, .fragile (tl_propset.c, C7) ---------------------------------------------- */

static tl_node_t set_node(const char *path, const tl_cred_t *c) {
    tl_node_t n;
    memset(&n, 0, sizeof n);
    CHECK_EQ_INT(tl_resolve(&scene, c, path, &n), 0);
    return n;
}

static int set_write(const char *path, const tl_cred_t *c, const char *text) {
    tl_node_t n = set_node(path, c);
    return tree_prop_set(&ctx, &n, c, path, text, strlen(text));
}

static void test_propset(void) {
    char why[WFS_WHY_LEN];
    static const tl_cred_t STRANGER = { .uid = 2000, .gid = 2000, .ngroups = 1, .groups = { 2000 } };
    setup();
    propset_err = 0;
    propset_calls = 0;
    memset(&last_propset, 0, sizeof last_propset);
    remove(ctx.audit_path);
    ctx.audit_fp = fopen(ctx.audit_path, "ab");
    CHECK(ctx.audit_fp != NULL);

    tl_node_t cls = set_node("shelf/gear/.class", &USER);
    CHECK_EQ_INT(tree_prop_is_set(&cls), 1);
    CHECK_EQ_INT(cls.writable, 1);
    tl_node_t pos = set_node("shelf/gear/.pos", &USER);
    CHECK_EQ_INT(tree_prop_is_set(&pos), 0);
    tl_node_t ml = set_node(".wfs/mode", &USER);
    CHECK_EQ_INT(tree_prop_is_set(&ml), 0);

    /* SEC-03: the owner may not write .class or .fragile; the why says so; nothing is sent */
    CHECK_EQ_INT(set_write("shelf/gear/.class", &USER, "mug\n"), EACCES);
    tree_why_get(&ctx, USER.uid, why, sizeof why);
    CHECK_STR_EQ(why, PROPS_WHY_OPERATOR_ONLY);
    tree_why_clear(&ctx, USER.uid);
    CHECK_EQ_INT(set_write("shelf/gear/.fragile", &USER, "yes\n"), EACCES);
    CHECK_EQ_INT(propset_calls, 0);

    /* the operator relabels the object: one message, the sanitised word, the writer's uid */
    CHECK_EQ_INT(set_write("shelf/gear/.class", &LEAD, "Coffee Mug\n"), 0);
    CHECK_EQ_INT(propset_calls, 1);
    CHECK_EQ_INT(last_propset.which, WFS_PROPSET_CLASS);
    CHECK_EQ_INT(last_propset.object_id, 20);
    CHECK_EQ_INT(last_propset.uid, LEAD.uid);
    CHECK_EQ_INT(last_propset.hdr.type, WFS_MSG_PROPSET_REQ);
    CHECK_EQ_INT(last_propset.hdr.version, WFS_IPC_VERSION);
    CHECK_STR_EQ(last_propset.cls, "coffee-mug");

    CHECK_EQ_INT(set_write("shelf/gear/.fragile", &LEAD, "yes\n"), 0);
    CHECK_EQ_INT(last_propset.which, WFS_PROPSET_FRAGILE);
    CHECK_EQ_INT(last_propset.fragile, 1);
    CHECK_EQ_INT(set_write("shelf/gear/.fragile", &LEAD, "no\n"), 0);
    CHECK_EQ_INT(last_propset.fragile, 0);

    /* .mass: the owner may write an estimate, never a measurement (spec 5.2) */
    CHECK_EQ_INT(set_write("shelf/gear/.mass", &USER, "0.31\n"), 0);
    CHECK_EQ_INT(last_propset.which, WFS_PROPSET_MASS);
    CHECK_NEAR(last_propset.mass_kg, 0.31, 1e-12);
    CHECK_EQ_INT(last_propset.flags & WFS_PROPSET_F_MEASURED, 0);
    int calls = propset_calls;
    CHECK_EQ_INT(set_write("shelf/gear/.mass", &USER, "0.31 kg (measured)\n"), EACCES);
    tree_why_get(&ctx, USER.uid, why, sizeof why);
    CHECK_STR_EQ(why, PROPS_WHY_MEASURED_OPERATOR_ONLY);
    CHECK_EQ_INT(propset_calls, calls);
    CHECK_EQ_INT(set_write("shelf/gear/.mass", &LEAD, "0.25\n"), 0);
    CHECK_EQ_INT(last_propset.flags & WFS_PROPSET_F_MEASURED, WFS_PROPSET_F_MEASURED);

    /* a caller with no w bit is refused before the text is read (FS-43) */
    calls = propset_calls;
    {
        tl_node_t n = set_node("shelf/gear/.mass", &LEAD);
        CHECK_EQ_INT(tree_prop_set(&ctx, &n, &STRANGER, "shelf/gear/.mass", "0.3\n", 4), EACCES);
    }
    CHECK_EQ_INT(propset_calls, calls);

    /* text that is no value: EINVAL, nothing sent */
    CHECK_EQ_INT(set_write("shelf/gear/.fragile", &LEAD, "maybe\n"), EINVAL);
    CHECK_EQ_INT(set_write("shelf/gear/.mass", &LEAD, "heavy\n"), EINVAL);
    CHECK_EQ_INT(set_write("shelf/gear/.class", &LEAD, "...\n"), EINVAL);
    CHECK_EQ_INT(propset_calls, calls);

    /* wfs-scene's answer reaches the writer: the object went away */
    propset_err = ENOENT;
    CHECK_EQ_INT(set_write("shelf/gear/.class", &LEAD, "mug\n"), ENOENT);
    propset_err = 0;

    /* every request that changes something is on the audit line, refused ones with the errno */
    const char *log = render(TC_LOG, &LEAD, NULL);
    CHECK(strstr(log, "set shelf/gear/.class -> coffee-mug") != NULL);
    CHECK(strstr(log, "set shelf/gear/.mass -> 0.250 kg (measured)") != NULL);
    CHECK(strstr(log, "refused") != NULL && strstr(log, "EACCES") != NULL);
    fclose(ctx.audit_fp);
    ctx.audit_fp = NULL;
    remove(ctx.audit_path);
}
