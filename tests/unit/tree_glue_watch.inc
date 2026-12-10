/* ---- poll() and select() wake only on a change (A1, stream.c) ------------------------------ */

static int fired, fired_slot;

static void on_fire(int slot, void *arg) {
    (void)arg;
    fired++;
    fired_slot = slot;
}

static void test_watch(void) {
    setup();
    tree_open_t a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    a.node = b.node = ctl(TC_MODE);
    a.cred = b.cred = USER;
    a.val = strdup("observe\n");                                 /* what the opens have read */
    b.val = strdup("observe\n");
    a.val_len = b.val_len = 8;

    int sa = tree_watch_add(&ctx, &a);
    int sb = tree_watch_add(&ctx, &b);
    CHECK(sa >= 1);
    CHECK_EQ_INT(sb, sa);                                        /* the same file shares a slot */
    fired = 0;
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 0);       /* nothing changed: nobody wakes */
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 0);
    CHECK_EQ_INT(fired, 0);
    ctx.mode = TREE_MODE_ACT;
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 1);
    CHECK_EQ_INT(fired_slot, sa - 1);
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 0);       /* woken once per change */
    tree_watch_drop(&ctx, sa);                                   /* one reference left */
    ctx.mode = TREE_MODE_OBSERVE;
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 1);
    tree_watch_drop(&ctx, sb);                                   /* the last: the slot is free */
    ctx.mode = TREE_MODE_ACT;
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 0);
    free(a.val);
    free(b.val);

    /* .wfs/events wakes when there are new lines, once. */
    tree_open_t ev;
    memset(&ev, 0, sizeof ev);
    ev.node = ctl(TC_EVENTS);
    ev.cred = USER;
    int se = tree_watch_add(&ctx, &ev);
    CHECK(se >= 1);
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 0);
    tree_event(&ctx, "moved", "orders/gear", "");
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 1);
    CHECK_EQ_INT(tree_watch_scan(&ctx, on_fire, NULL), 0);
    tree_watch_drop(&ctx, se);

    /* A full table says 0 (the glue then falls back); it never hands out a slot twice. */
    int slots[WFS_TREE_WATCHES];
    tree_open_t p;
    memset(&p, 0, sizeof p);
    p.node.kind = TK_PROPERTY;
    p.node.sel = PROP_POSE;
    for (int i = 0; i < WFS_TREE_WATCHES; i++) {
        p.node.id = 100 + (uint32_t)i;
        slots[i] = tree_watch_add(&ctx, &p);
        CHECK(slots[i] >= 1);
        for (int j = 0; j < i; j++) CHECK(slots[j] != slots[i]);
    }
    p.node.id = 999;
    CHECK_EQ_INT(tree_watch_add(&ctx, &p), 0);
    for (int i = 0; i < WFS_TREE_WATCHES; i++) tree_watch_drop(&ctx, slots[i]);
    tree_watch_drop(&ctx, 0);                                    /* no slot: harmless */
    p.node.id = 999;
    CHECK(tree_watch_add(&ctx, &p) >= 1);
}

/* ---- advisory locks (tl_lock.c; FS-70 to FS-72) ------------------------------------------- */

static void test_locks(void) {
    setup();
    tree_open_t a, b, f;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    memset(&f, 0, sizeof f);
    a.node.kind = b.node.kind = TK_OBJECT;
    a.node.id = b.node.id = 20;
    uint32_t pid = 0;

    CHECK_EQ_INT(tree_lock_apply(&ctx, &a, 1, 100, TREE_LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(a.lock_kind, LOCK_EXCLUSIVE);
    CHECK_EQ_INT(tree_lock_apply(&ctx, &b, 2, 200, TREE_LOCK_EXCLUSIVE), EAGAIN);
    CHECK_EQ_INT(tree_lock_apply(&ctx, &b, 2, 200, TREE_LOCK_SHARED), EAGAIN);
    CHECK_EQ_INT(tree_lock_check_move(&ctx, &scene, 20, 200, &pid), EBUSY);   /* FS-70 */
    CHECK_EQ_INT((int)pid, 100);
    CHECK_EQ_INT(tree_lock_check_move(&ctx, &scene, 20, 100, &pid), 0);       /* the holder may */
    CHECK_EQ_INT(tree_lock_check_move(&ctx, &scene, 21, 200, &pid), 0);       /* another object */
    tree_lock_close(&ctx, 1);                                                 /* FS-71: last close */
    CHECK_EQ_INT(tree_lock_check_move(&ctx, &scene, 20, 200, &pid), 0);

    CHECK_EQ_INT(tree_lock_apply(&ctx, &a, 1, 100, TREE_LOCK_SHARED), 0);
    CHECK_EQ_INT(tree_lock_apply(&ctx, &b, 2, 200, TREE_LOCK_SHARED), 0);
    CHECK_EQ_INT(tree_lock_check_move(&ctx, &scene, 20, 300, &pid), 0);       /* FS-72 */
    CHECK_EQ_INT(tree_lock_apply(&ctx, &a, 1, 100, TREE_LOCK_UNLOCK), 0);
    CHECK_EQ_INT(a.lock_kind, 0);
    CHECK_EQ_INT(tree_lock_apply(&ctx, &a, 1, 100, TREE_LOCK_UNLOCK), 0);     /* unlocking nothing */
    tree_lock_close(&ctx, 2);

    f.node.kind = TK_PROPERTY;                                   /* only an object directory locks */
    CHECK_EQ_INT(tree_lock_apply(&ctx, &f, 3, 100, TREE_LOCK_EXCLUSIVE), EINVAL);
    CHECK_EQ_INT(tree_lock_apply(&ctx, &a, 0, 100, TREE_LOCK_EXCLUSIVE), EINVAL);

    for (int i = 0; i < WFS_LOCKS_MAX; i++) {                    /* a full table is said, not hidden */
        f.node.kind = TK_OBJECT;
        f.node.id = 1000 + (uint32_t)i;
        CHECK_EQ_INT(tree_lock_apply(&ctx, &f, 50 + (uint64_t)i, 100, TREE_LOCK_SHARED), 0);
    }
    f.node.id = 5000;
    CHECK_EQ_INT(tree_lock_apply(&ctx, &f, 5000, 100, TREE_LOCK_SHARED), ENOLCK);
}
