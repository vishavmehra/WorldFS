/* tests/unit/chain_referee.h -- the chain's scene handed to the real referee (host only).
 * Shared by test_chain_referee.c and test_chain_referee_demo.c. The scene is built by the real
 * scene_model_build from the tracker's tracks, the demo's places, data/class_properties.csv
 * and data/rules.demo; the objects are the ones the chain produced, not the truth objects.
 *
 * The chain sees the flat world, so each track is lifted, in a copy of the tracker, to the height
 * the truth object has in the demo (the truth z minus the flat z: what ch_build_world took off).
 * The places are the demo's, given, not perceived. The names are the name table's: which gear is
 * "gear" depends on the order the tracker confirmed them, so a truth object is addressed by
 * perceived(i), the name its track got. */
#ifndef WFS_CHAIN_REFEREE_H
#define WFS_CHAIN_REFEREE_H

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "chain_common.h"

#define CR_SEC       1000000000ULL
#define CR_TEXT_CAP  16384
#define CR_VISHAV    1002u
#define CR_STOCK_GID 100u
#define CR_MOTOR     7               /* indices into CH_SPEC */

static ch_t C, D;                    /* the perceived world; the demo layout, places only */
static ch_run_t RUN;
static wfs_tracker_t T;              /* a copy of the chain's tracker, objects on their shelves */
static wfs_scene_t SC;
static wfs_class_table_t CLASSES;
static wfs_rules_t RULES;
static placement_grid_t GRID;
static referee_request_t RQ;
static referee_verdict_t V;
static char CR_TEXT[CR_TEXT_CAP];

static inline const char *perceived(int truth) {
    return RUN.r[truth].name;
}

static inline int cr_read(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return -1;
    }
    *len = fread(CR_TEXT, 1, CR_TEXT_CAP, f);
    fclose(f);
    return 0;
}

static inline int cr_group_named(void *ctx, uint32_t gid, const char *name) {
    (void)ctx;
    return gid == CR_STOCK_GID && strcmp(name, "stock") == 0;
}

static inline wfs_object_t *cr_obj(const char *name) {
    for (uint32_t i = 0; i < SC.n_objects; i++) {
        if (strcmp(SC.objects[i].name, name) == 0) {
            return &SC.objects[i];
        }
    }
    fprintf(stderr, "the scene has no object %s\n", name);
    UT_FAILED++;
    return &SC.objects[0];
}

/* Where the object stands, as a tree path without /world/ ("shelf/upper"). */
static inline int cr_parent_is(const char *name, const char *want) {
    char p[128];
    referee_path_of(&SC, cr_obj(name)->parent_id, p, sizeof p);
    return strcmp(p, want) == 0;
}

static inline int cr_judge(const char *name, int dst_place) {
    RQ.msg.object_id = cr_obj(name)->id;
    RQ.msg.dst_id = (uint32_t)dst_place;
    int rc = referee_judge(&SC, &RQ, C.t_ns + CR_SEC / 10, &RULES, &GRID, &V);
    printf("chain-referee: %s -> place %d: %s, check '%s', why: %s\n", name, dst_place,
           wfs_errno_name(rc), V.check, V.why);
    return rc;
}

/* Runs the chain for `frames`, then builds the scene and the request (vishav, group stock, act). */
static inline void cr_setup(int frames) {
    size_t len = 0;
    wfs_scene_name_t nm[WFS_NAMES_MAX];
    ch_init(&C, CH_FLAT);
    for (int f = 0; f < frames; f++) {
        ch_step(&C, 0.0, 0.0);
        ch_note(&C, &RUN);
    }
    ch_build_world(&D, CH_DEMO);
    memcpy(&T, &C.tr, sizeof T);
    for (int i = 0; i < C.nobj; i++) {
        double lift = CH_SPEC[i].prim.c[2] - C.obj[i].prim.c[2];
        for (int k = 0; k < WFS_MAX_OBJECTS; k++) {
            if (T.tracks[k].used && T.tracks[k].id == RUN.r[i].id) {
                T.tracks[k].pose.p[2] += lift;
                T.tracks[k].anchor[2] += lift;
            }
        }
    }
    for (uint32_t i = 0; i < C.names.n; i++) {
        nm[i].id = C.names.e[i].id;
        memcpy(nm[i].name, C.names.e[i].name, sizeof nm[i].name);
        nm[i].uid = C.names.e[i].uid;
        nm[i].gid = C.names.e[i].gid;
        nm[i].mode = C.names.e[i].mode;
    }
    CHECK_EQ_INT(cr_read("data/class_properties.csv", &len), 0);
    CHECK(mass_parse_table(&CLASSES, CR_TEXT, len) > 0);
    wfs_scene_params_t prm = { C.t_ns, 1001, CR_STOCK_GID, 0664 };
    scene_model_build(&SC, &T, D.places, (uint32_t)D.nplaces, nm, C.names.n, &CLASSES, &prm);
    CHECK_EQ_INT(cr_read("data/rules.demo", &len), 0);
    wfs_rules_error_t perr;
    CHECK_EQ_INT(rules_parse(CR_TEXT, len, &RULES, &perr), 0);
    memset(&RQ, 0, sizeof RQ);
    RQ.msg.uid = CR_VISHAV;
    RQ.msg.gid = CR_STOCK_GID;
    RQ.msg.ngroups = 1;
    RQ.msg.groups[0] = CR_STOCK_GID;
    RQ.caller_pid = 4242;
    RQ.gid_is_named = cr_group_named;
    RQ.world.act = 1;
}

#endif /* WFS_CHAIN_REFEREE_H */
