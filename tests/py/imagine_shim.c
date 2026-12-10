/* tests/py/imagine_shim.c -- host stand-in for the process that hosts imagination (the referee, or
 * the tree after it), for tests/py/test_imagine_rollout.py.
 *
 * Built with the REAL qnx/imagine/imagine.c. It does what the host process would do around the
 * rollout, on a named scenario made from tests/unit/whatif_world.h:
 *     imagine_shim risk  <scenario>                      risk mask of the placement
 *     imagine_shim build <scenario> <req.bin>            imagine_build, request written as bytes
 *     imagine_shim judge <scenario> <req.bin> <rp.bin>   imagine_judge on the reply file
 * and prints one "key=value" per line. It reads no clock and sends nothing; the python side is the
 * host service. Not part of the QNX build. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "whatif_world.h"
#include "../../qnx/imagine/imagine.h"

#define PI 3.14159265358979323846

typedef struct {
    uint32_t     object_id;
    uint32_t     dst_id;
    wfs_pose_t   at;
} scenario_t;

static void lean(wfs_pose_t *p, double deg) {          /* about y, so the top leans toward +x */
    double a = deg * PI / 180.0;
    p->q[0] = cos(a / 2.0);
    p->q[1] = 0.0;
    p->q[2] = sin(a / 2.0);
    p->q[3] = 0.0;
}

/* A thin tall post: the bolt, 2 x 2 x 14 cm, 1 kg. */
static wfs_object_t *make_post(wfs_scene_t *sc) {
    wfs_object_t *b = ww_obj(sc, W_BOLT);
    b->size[2] = 0.14;
    b->mass_kg = 1.0;
    return b;
}

static int scenario(const char *name, wfs_scene_t *sc, scenario_t *s) {
    ww_world(sc);
    memset(s, 0, sizeof *s);
    s->dst_id = W_BENCH;                                 /* its top is at z 0.30 */
    s->object_id = W_GEAR;
    if (strcmp(name, "flat") == 0) {                     /* the gear, well clear of the bolt */
        s->at = ww_pose(0.30, 0.10, 0.32);
    } else if (strcmp(name, "leaning") == 0) {           /* a post set down already leaning */
        make_post(sc);
        s->object_id = W_BOLT;
        s->at = ww_pose(0.40, 0.00, 0.37);
        lean(&s->at, 20.0);
    } else if (strcmp(name, "overhang") == 0) {          /* its centre is past the shelf's edge */
        s->dst_id = W_SHELF;
        s->at = ww_pose(0.515, 0.20, 0.42);
    } else if (strcmp(name, "crowded") == 0) {           /* the nut is 2 cm inside where it goes */
        wfs_object_t *n = ww_obj(sc, W_NUT);
        n->parent_id = W_BENCH;
        n->pose = ww_pose(0.43, 0.00, 0.315);
        ww_obj(sc, W_BOLT)->pose = ww_pose(0.55, -0.15, 0.33);     /* out of the way */
        s->at = ww_pose(0.40, 0.00, 0.32);
    } else {
        return -1;
    }
    return 0;
}

static int write_file(const char *path, const void *buf, size_t n) {
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        return -1;
    }
    size_t w = fwrite(buf, 1, n, f);
    return fclose(f) == 0 && w == n ? 0 : -1;
}

static int read_file(const char *path, void *buf, size_t n) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return -1;
    }
    size_t r = fread(buf, 1, n + 1, f);                  /* one over: a longer file is an error */
    fclose(f);
    return r == n ? 0 : -1;
}

int main(int argc, char **argv) {
    static wfs_scene_t sc;
    static wfs_msg_imagine_req_t rq;
    static wfs_msg_imagine_reply_t rp;
    wfs_imagine_verdict_t v;
    scenario_t s;
    if (argc < 3 || scenario(argv[2], &sc, &s) != 0) {
        fprintf(stderr, "usage: imagine_shim risk|build|judge <scenario> [files]\n");
        return 2;
    }
    if (strcmp(argv[1], "risk") == 0) {
        printf("risk=%u\n", imagine_risk(&sc, s.object_id, s.dst_id, &s.at));
        return 0;
    }
    if (strcmp(argv[1], "build") == 0 && argc == 4) {
        int e = imagine_build(&sc, s.object_id, s.dst_id, &s.at, 77, &rq);
        printf("build=%d\n", e);
        return e == 0 && write_file(argv[3], &rq, sizeof rq) == 0 ? 0 : 1;
    }
    if (strcmp(argv[1], "judge") == 0 && argc == 5) {
        if (read_file(argv[3], &rq, sizeof rq) != 0 || read_file(argv[4], &rp, sizeof rp) != 0) {
            fprintf(stderr, "cannot read the request or the reply\n");
            return 1;
        }
        int r = imagine_judge(&sc, &rq, &rp, &v);
        printf("result=%d\nerr=%d\ncheck=%s\nwhy=%s", r, v.err, v.check, v.why);
        return 0;
    }
    fprintf(stderr, "usage: imagine_shim risk|build|judge <scenario> [files]\n");
    return 2;
}
