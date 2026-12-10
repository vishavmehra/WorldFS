/* tests/py/person_shim.c -- host driver of qnx/eyes/person.c for tests/py/test_person_detect.py.
 *
 *     person_shim <depth.bin> <spec.txt>
 *
 * depth.bin: 640 x 480 uint16 little-endian millimetres, row by row. spec.txt, one item a line:
 *     cam px py pz qw qx qy qz        camera to bench pose
 *     k fx fy cx cy                   intrinsics
 *     seed n
 *     place x y z ex ey container zone   a row of the site's place table (z: top of the surface)
 *     obj shape sx sy sz x y z state     a tracked object (shape 0 box 1 cylinder 2 sphere)
 *     arm q0 q1 q2 q3 q4 q5 q6           joint angles; absent: no arm mask
 * Prints "n <count>" and then one line per component, biggest first:
 *     ms <milliseconds of person_find on this machine, CPU time>
 *     comp <kind> <at_edge> <cx> <cy> <length> <width> <top> <area> <pts> <ax> <ay>
 * Reads the host's CPU clock around person_find (the "ms" line) and nothing else; makes no
 * network call. Not part of the QNX build. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../qnx/eyes/person.h"

static uint16_t             g_depth[(size_t)WFS_CAM_W * WFS_CAM_H];
static wfs_person_scratch_t g_scr;
static wfs_person_t         g_out[WFS_PERSON_MAX];
static wfs_place_t          g_places[WFS_MAX_PLACES];
static wfs_object_t         g_objs[WFS_MAX_OBJECTS];

static int read_depth(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return -1;
    }
    unsigned char *raw = malloc(sizeof g_depth);
    const size_t got = raw != NULL ? fread(raw, 1, sizeof g_depth, f) : 0;
    fclose(f);
    if (got != sizeof g_depth) {
        free(raw);
        return -1;
    }
    for (size_t i = 0; i < sizeof g_depth / sizeof g_depth[0]; i++) {
        g_depth[i] = (uint16_t)(raw[2 * i] | (raw[2 * i + 1] << 8));
    }
    free(raw);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 3 || read_depth(argv[1]) != 0) {
        fprintf(stderr, "usage: person_shim depth.bin spec.txt\n");
        return 2;
    }
    FILE *sp = fopen(argv[2], "r");
    if (sp == NULL) {
        return 2;
    }
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = g_depth;
    in.w = WFS_CAM_W;
    in.h = WFS_CAM_H;
    double arm[WFS_ARM_NJOINTS];
    uint32_t nplaces = 0, nobjs = 0;
    char word[16];
    while (fscanf(sp, "%15s", word) == 1) {
        if (strcmp(word, "cam") == 0) {
            wfs_pose_t *c = &in.cam_to_bench;
            if (fscanf(sp, "%lf %lf %lf %lf %lf %lf %lf", &c->p[0], &c->p[1], &c->p[2], &c->q[0],
                       &c->q[1], &c->q[2], &c->q[3]) != 7) {
                return 2;
            }
        } else if (strcmp(word, "k") == 0) {
            if (fscanf(sp, "%lf %lf %lf %lf", &in.k.fx, &in.k.fy, &in.k.cx, &in.k.cy) != 4) {
                return 2;
            }
        } else if (strcmp(word, "seed") == 0) {
            unsigned long long s;
            if (fscanf(sp, "%llu", &s) != 1) {
                return 2;
            }
            in.seed = s;
        } else if (strcmp(word, "place") == 0 && nplaces < WFS_MAX_PLACES) {
            wfs_place_t *p = &g_places[nplaces];
            int cont, zone;
            memset(p, 0, sizeof *p);
            if (fscanf(sp, "%lf %lf %lf %lf %lf %d %d", &p->pose.p[0], &p->pose.p[1],
                       &p->pose.p[2], &p->extent[0], &p->extent[1], &cont, &zone) != 7) {
                return 2;
            }
            p->id = ++nplaces;
            p->pose.q[0] = 1.0;
            p->is_container = (uint8_t)cont;
            p->is_zone = (uint8_t)zone;
            p->opening[0] = p->extent[0] - 0.02;
            p->opening[1] = p->extent[1] - 0.02;
            p->opening[2] = cont ? p->pose.p[2] - 0.01 : 0.0;
        } else if (strcmp(word, "obj") == 0 && nobjs < WFS_MAX_OBJECTS) {
            wfs_object_t *o = &g_objs[nobjs];
            unsigned shape, state;
            memset(o, 0, sizeof *o);
            if (fscanf(sp, "%u %lf %lf %lf %lf %lf %lf %u", &shape, &o->size[0], &o->size[1],
                       &o->size[2], &o->pose.p[0], &o->pose.p[1], &o->pose.p[2], &state) != 8) {
                return 2;
            }
            o->id = ++nobjs;
            o->shape = shape;
            o->state = state;
            o->pose.q[0] = 1.0;
        } else if (strcmp(word, "arm") == 0) {
            for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
                if (fscanf(sp, "%lf", &arm[j]) != 1) {
                    return 2;
                }
            }
            in.arm_q = arm;
        } else {
            fprintf(stderr, "unknown item %s\n", word);
            return 2;
        }
    }
    fclose(sp);
    in.places = g_places;
    in.n_places = nplaces;
    const clock_t t0 = clock();
    const int n = person_find(&in, g_objs, nobjs, &g_scr, g_out, WFS_PERSON_MAX);
    const double ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("n %d\nms %.1f\n", n, ms);
    for (int i = 0; i < n; i++) {
        const wfs_person_t *c = &g_out[i];
        printf("comp %u %d %.4f %.4f %.4f %.4f %.4f %.5f %u %.4f %.4f\n", c->kind, c->at_edge,
               c->centre[0], c->centre[1], c->length_m, c->width_m, c->top_m, c->area_m2, c->pts,
               c->axis[0], c->axis[1]);
    }
    return n < 0 ? 1 : 0;
}
