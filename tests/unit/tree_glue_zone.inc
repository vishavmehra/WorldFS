/* ---- mkdir and rmdir of a zone (tl_zone.c, FS-24 to FS-29) ------------------------------------ */

static void zone_world(void) {
    setup();
    wfs_place_t *shelf = &scene.places[0];
    shelf->pose.p[0] = 0.40; shelf->pose.p[1] = 0.30; shelf->pose.p[2] = 0.20;
    shelf->pose.q[0] = 1.0;
    shelf->extent[0] = 0.50; shelf->extent[1] = 0.30;
    zone_calls = zone_remove_calls = 0;
    zone_err = 0;
    memset(&last_zone, 0, sizeof last_zone);
    memset(&last_zone_remove, 0, sizeof last_zone_remove);
    remove(ctx.audit_path);
    ctx.audit_fp = fopen(ctx.audit_path, "ab");
    CHECK(ctx.audit_fp != NULL);
}

static void add_zone(uint32_t id, const char *name, uint32_t parent) {
    wfs_place_t *z = &scene.places[scene.n_places++];
    memset(z, 0, sizeof *z);
    z->id = id;
    z->parent_id = parent;
    snprintf(z->name, sizeof z->name, "%s", name);
    z->is_zone = 1;
    z->uid = 1001; z->gid = 100; z->mode = 0775;
    z->pose.q[0] = 1.0;
    z->extent[0] = 0.1; z->extent[1] = 0.1;
}

static void test_zone(void) {
    char why[WFS_WHY_LEN];
    static const tl_cred_t STRANGER = { .uid = 2000, .gid = 2000, .ngroups = 1, .groups = { 2000 } };
    zone_world();

    /* mkdir by the owner of the shelf: the region is the whole free surface, the owner is the caller */
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, "shelf/staging", 0777), 0);
    CHECK_EQ_INT(zone_calls, 1);
    CHECK_EQ_INT(last_zone.hdr.type, WFS_MSG_ZONE_CREATE);
    CHECK_EQ_INT(last_zone.hdr.version, WFS_IPC_VERSION);
    CHECK_STR_EQ(last_zone.zone.name, "staging");
    CHECK_EQ_INT(last_zone.zone.parent_id, 1);
    CHECK_EQ_INT(last_zone.zone.is_zone, 1);
    CHECK_EQ_INT(last_zone.zone.uid, USER.uid);
    CHECK_EQ_INT(last_zone.zone.gid, USER.gid);
    CHECK_EQ_INT(last_zone.zone.mode, 0775);                  /* FS-24: 0777 masked by 0775 */
    CHECK(last_zone.zone.extent[0] >= WFS_OBJ_MIN_M && last_zone.zone.extent[1] >= WFS_OBJ_MIN_M);
    CHECK(last_zone.zone.extent[0] <= 0.5 + 1e-9 && last_zone.zone.extent[1] <= 0.3 + 1e-9);

    /* FS-26: no w on the parent; FS-25: inside an object; D-96: inside a view; names */
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &STRANGER, "shelf/other", 0755), EACCES);
    tree_why_get(&ctx, STRANGER.uid, why, sizeof why);
    CHECK(why[0] != '\0');
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, "shelf/gear/x", 0755), EPERM);
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, "by-class/x", 0755), EROFS);
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, "shelf/gear", 0755), EEXIST);
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, "shelf/Bad Name", 0755), EINVAL);
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, "nowhere/x", 0755), ENOENT);
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, ".wfs/x", 0755), EPERM);
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, "x", 0755), EPERM);          /* in the root */
    CHECK_EQ_INT(zone_calls, 1);                                            /* none of them sent */

    /* wfs-scene's answer reaches the caller */
    zone_err = ENOSPC;
    CHECK_EQ_INT(tree_zone_mkdir(&ctx, &USER, "shelf/more", 0755), ENOSPC);
    zone_err = 0;
    CHECK_EQ_INT(zone_calls, 2);

    /* rmdir: an empty zone goes (FS-27) */
    add_zone(4, "staging", 1);
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "shelf/staging"), 0);
    CHECK_EQ_INT(zone_remove_calls, 1);
    CHECK_EQ_INT(last_zone_remove.zone_id, 4);
    CHECK_EQ_INT(last_zone_remove.uid, USER.uid);
    CHECK_EQ_INT(last_zone_remove.hdr.type, WFS_MSG_ZONE_REMOVE);
    /* FS-29: not an object, a configured place, a view directory; FS-26: needs w */
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "shelf/gear"), EPERM);
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "shelf"), EPERM);
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "by-class"), EPERM);
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, ".wfs"), EPERM);
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "shelf/staging/x"), ENOENT);
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &STRANGER, "shelf/staging"), EACCES);
    CHECK_EQ_INT(zone_remove_calls, 1);
    /* FS-28: not empty */
    scene.objects[0].parent_id = 4;
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "shelf/staging"), ENOTEMPTY);
    scene.objects[0].parent_id = 1;
    add_zone(5, "inner", 4);
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "shelf/staging"), ENOTEMPTY);
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "shelf/staging/inner"), 0);
    CHECK_EQ_INT(last_zone_remove.zone_id, 5);
    CHECK_EQ_INT(zone_remove_calls, 2);
    zone_err = EPERM;                                       /* wfs-scene says it is configured */
    CHECK_EQ_INT(tree_zone_rmdir(&ctx, &USER, "shelf/staging/inner"), EPERM);
    zone_err = 0;

    /* the audit line (FS-120) and the refused event (FS-111) */
    const char *log = render(TC_LOG, &LEAD, NULL);
    CHECK(strstr(log, "mkdir shelf/staging") != NULL);
    CHECK(strstr(log, "rmdir shelf/staging") != NULL);
    CHECK(strstr(log, "refused") != NULL && strstr(log, "EEXIST") != NULL);
    uint32_t cur = 0;
    const char *ev = render(TC_EVENTS, &LEAD, &cur);
    CHECK(strstr(ev, "refused shelf/other EACCES") != NULL);
    fclose(ctx.audit_fp);
    ctx.audit_fp = NULL;
    remove(ctx.audit_path);
}
