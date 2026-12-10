/* ---- .history, .picklist, .status, .min, .image.jpg (tl_props.c) ------------------------------ */

static tl_node_t prop_node(prop_id_e p, uint32_t owner) {
    tl_node_t n;
    memset(&n, 0, sizeof n);
    n.kind = TK_PROPERTY;
    n.sel = (uint32_t)p;
    n.id = n.parent_id = owner;
    return n;
}

static const char *prop_text(prop_id_e p, uint32_t owner, int *err) {
    static char buf[WFS_TREE_VAL_MAX];
    tl_node_t n = prop_node(p, owner);
    size_t len = 0;
    *err = tree_prop_render(&ctx, &scene, &n, buf, sizeof buf - 1, &len);
    buf[*err == 0 ? len : 0] = '\0';
    return buf;
}

static int events_have(const char *needle) {
    char buf[4096];
    uint32_t cursor = 0;
    size_t n = tl_events_read(&ctx.events, &cursor, buf, sizeof buf - 1);
    buf[n] = '\0';
    return strstr(buf, needle) != NULL;
}

/* SOI, a one-component baseline frame header of h x w, EOI: what props_check_image accepts. */
static size_t tiny_jpeg(uint8_t *out, unsigned w, unsigned h) {
    size_t n = 0;
    out[n++] = 0xFF; out[n++] = 0xD8;
    out[n++] = 0xFF; out[n++] = 0xC0; out[n++] = 0x00; out[n++] = 0x0B; out[n++] = 8;
    out[n++] = (uint8_t)(h >> 8); out[n++] = (uint8_t)h;
    out[n++] = (uint8_t)(w >> 8); out[n++] = (uint8_t)w;
    out[n++] = 1; out[n++] = 1; out[n++] = 0x11; out[n++] = 0;
    out[n++] = 0xFF; out[n++] = 0xD9;
    return n;
}

static wfs_thumb_block_t thumbs;

static void test_props(void) {
    int err;
    setup();

    /* .history: one line per move, newest last, naming the places; gone with the object. */
    CHECK_STR_EQ(prop_text(PROP_HISTORY, 20, &err), "");
    CHECK_EQ_INT(err, 0);
    tree_history_push(&ctx, 20, "shelf/gear", "orders/gear", 1001);
    tree_history_push(&ctx, 20, "orders/gear", "bin/gear", 1002);
    const char *h = prop_text(PROP_HISTORY, 20, &err);
    CHECK(strstr(h, " shelf -> orders uid=1001\n") != NULL);
    CHECK(strstr(h, " orders -> bin uid=1002\n") != NULL);
    CHECK(strstr(h, "uid=1001") < strstr(h, "uid=1002"));
    tree_props_tick(&ctx);                                       /* gear is still in the scene */
    CHECK(strstr(prop_text(PROP_HISTORY, 20, &err), "uid=1001") != NULL);
    scene.n_objects = 0;
    tree_props_tick(&ctx);
    CHECK_STR_EQ(prop_text(PROP_HISTORY, 20, &err), "");

    /* .picklist: replaced whole by a good text, kept by a bad one; .status follows the tote. */
    setup();
    tl_node_t pl = prop_node(PROP_PICKLIST, 2);
    CHECK_EQ_INT(tree_prop_write(&ctx, &pl, "gear\ngear\n", 10), 0);
    CHECK_STR_EQ(prop_text(PROP_PICKLIST, 2, &err), "gear\ngear\n");
    CHECK_EQ_INT(tree_prop_write(&ctx, &pl, "Bad Name\n", 9), EINVAL);
    CHECK_STR_EQ(prop_text(PROP_PICKLIST, 2, &err), "gear\ngear\n");
    CHECK_STR_EQ(prop_text(PROP_STATUS, 2, &err), "open\n");
    for (int i = 0; i < 2; i++) {                                /* two gears into the tote */
        wfs_object_t *o = i == 0 ? &scene.objects[0] : &scene.objects[scene.n_objects++];
        o->id = 20 + (uint32_t)i;
        o->parent_id = 2;
        snprintf(o->name, sizeof o->name, "gear%d", i);
        snprintf(o->cls, sizeof o->cls, "gear");
        o->state = ST_RESTING;
    }
    CHECK_STR_EQ(prop_text(PROP_STATUS, 2, &err), "complete\n");
    tree_props_tick(&ctx);                                       /* latch: it has been complete */
    CHECK(!events_have(" short orders"));
    scene.objects[1].parent_id = 1;                              /* one leaves */
    tree_props_tick(&ctx);
    CHECK(events_have(" short orders"));                         /* once, with its place's path */
    CHECK_STR_EQ(prop_text(PROP_STATUS, 2, &err), "short\n");
    CHECK_EQ_INT(tree_prop_write(&ctx, &(tl_node_t){ .kind = TK_PROPERTY, .sel = PROP_STATUS,
                                                      .id = 2 }, "x", 1), EACCES);   /* FS-76 */

    /* .min: the count of a stock place, and one "low" event per crossing. */
    setup();
    tl_node_t mn = prop_node(PROP_MIN, 1);
    CHECK_STR_EQ(prop_text(PROP_MIN, 1, &err), "0\n");
    CHECK_EQ_INT(tree_prop_write(&ctx, &mn, "2\n", 2), 0);
    CHECK_EQ_INT(tree_prop_write(&ctx, &mn, "-1\n", 3), EINVAL);
    CHECK_STR_EQ(prop_text(PROP_MIN, 1, &err), "2\n");
    tree_props_tick(&ctx);                                       /* one gear in shelf, minimum two */
    CHECK(events_have(" low shelf"));
    uint32_t before = ctx.events.head;
    tree_props_tick(&ctx);
    CHECK_EQ_INT(ctx.events.head, before);                       /* no second event for the same dip */

    /* .image.jpg: nothing until wfs-eyes has made the block, then what it left, if it is a picture. */
    prop_text(PROP_IMAGE, 20, &err);
    CHECK_EQ_INT(err, ENOENT);
    memset(&thumbs, 0, sizeof thumbs);
    thumb_shm_init(&thumbs);
    ctx.thumb = &thumbs;
    prop_text(PROP_IMAGE, 20, &err);
    CHECK_EQ_INT(err, ENOENT);                                   /* no picture of gear yet */
    uint8_t jpg[64];
    size_t jn = tiny_jpeg(jpg, 40, 30);
    CHECK(thumb_shm_put(&thumbs, 20, jpg, jn, 1) >= 0);
    prop_text(PROP_IMAGE, 20, &err);
    CHECK_EQ_INT(err, 0);
    tl_node_t im = prop_node(PROP_IMAGE, 20);
    static char ib[WFS_TREE_VAL_MAX];
    size_t il = 0;
    CHECK_EQ_INT(tree_prop_render(&ctx, &scene, &im, ib, sizeof ib, &il), 0);
    CHECK_EQ_INT(il, jn);
    CHECK(memcmp(ib, jpg, jn) == 0);
    jpg[0] = 0;                                                  /* bytes that are no picture */
    CHECK(thumb_shm_put(&thumbs, 20, jpg, jn, 2) >= 0);
    prop_text(PROP_IMAGE, 20, &err);
    CHECK_EQ_INT(err, EIO);
    ctx.thumb = NULL;
}

/* tree_stream_forget waits for a scan that has the open in hand, so the open is not freed under
 * it (a client that dies while the timer thread is reading its file). */
static pthread_t forget_thread;
static volatile int scan_done, forget_returned;
static tree_open_t forget_op;

static void *forget_main(void *arg) {
    (void)arg;
    tree_stream_forget(&ctx, &forget_op);
    forget_returned = 1;
    return NULL;
}

static void on_slow_reply(int rcvid, tree_open_t *op, const char *data, size_t n, void *arg) {
    (void)rcvid; (void)op; (void)data; (void)n; (void)arg;
    pthread_create(&forget_thread, NULL, forget_main, NULL);
    for (int i = 0; i < 200 && !forget_returned; i++) {          /* 100 ms: forget must not return */
        struct timespec ts = { 0, 500000L };
        nanosleep(&ts, NULL);
    }
    CHECK_EQ_INT(forget_returned, 0);                            /* it is waiting for this scan */
}

static void test_forget_waits_for_scan(void) {
    setup();
    memset(&forget_op, 0, sizeof forget_op);
    forget_op.node = ctl(TC_MODE);
    forget_op.cred = USER;
    forget_op.val = calloc(1, WFS_TREE_VAL_MAX);
    CHECK_EQ_INT(tree_stream_add(&ctx, 55, &forget_op, 100), 0);
    ctx.mode = TREE_MODE_ACT;                                    /* the value differs from the one parked on */
    forget_op.seen_hash = 1;
    forget_returned = 0;
    CHECK_EQ_INT(tree_stream_scan(&ctx, on_slow_reply, NULL), 1);
    pthread_join(forget_thread, NULL);
    CHECK_EQ_INT(forget_returned, 1);
    free(forget_op.val);
}
