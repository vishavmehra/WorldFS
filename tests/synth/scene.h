/* tests/synth/scene.h -- whole test scenes for the frame tests (host only).
 *
 * A bench (z = 0, a big thin box) with up to two shelf levels as steps: block A (top z = 0.12,
 * x 0.60 to 1.00) and block B (top z = 0.24, x 1.00 to 1.40), each 1.2 m wide so that a free
 * strip of the top is wider than the 35 cm window the support test needs. One row of objects
 * stands on each level, across the line of sight, 15 cm apart, so that none hides another
 * (the test is about the geometry, not occlusion). An arm may be added as capsules. The camera
 * looks down at 50 to 60 degrees from 1.3 m. Prim order: bench, blocks, objects, arm. */
#ifndef WFS_SYNTH_SCENE_H
#define WFS_SYNTH_SCENE_H

#include "synth.h"

#define SCENE_MAX_PRIMS 40
#define SCENE_MAX_OBJ   12
#define SCENE_PITCH_M   0.15      /* spacing of objects along a row */

typedef struct {
    synth_prim_t prims[SCENE_MAX_PRIMS];
    uint8_t      color[SCENE_MAX_PRIMS][3];
    int          nprims;
    int          obj0, nobj;       /* objects are prims[obj0 .. obj0 + nobj) */
    int          nlevels;          /* support planes the scene has: bench + shelf levels */
    double       level_z[3];       /* their heights, bench first */
    wfs_pose_t   cam;
} synth_scene_t;

typedef struct {
    uint64_t       seed;           /* same seed, same scene */
    int            nobj;           /* 0 .. SCENE_MAX_OBJ, spread over the levels, 4 per row at most */
    int            levels;         /* 1 bench only, 2 + shelf A, 3 + shelf B */
    double         max_size;       /* longest side or diameter of an object; <= 0.15 */
    double         row_y;          /* lateral shift of every row, to leave room for an arm */
    const wfs_capsule_t *arm;      /* optional: capsules to render, with radius scaled by */
    int            narm;
    double         arm_scale;
} synth_scene_spec_t;

/* Builds the scene. Returns 0, or -1 when no layout in 300 tries keeps every object in the
 * picture and at least 97% visible. */
int synth_scene_build(const synth_scene_spec_t *spec, synth_scene_t *s);

/* The 11 words' exemplar colours, indexed 0..10 in this order: black white grey red orange
 * yellow green blue purple pink brown. Object i of a scene is painted with word (seed + i) % 11. */
extern const uint8_t SYNTH_PALETTE[11][3];
extern const wfs_intrinsics_t SYNTH_K;   /* 640 x 480, f = 525 */
extern const char *const SYNTH_WORDS[11];

#endif /* WFS_SYNTH_SCENE_H */
