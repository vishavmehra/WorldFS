/* tests/synth/synth.h -- analytic depth renderer for the perception tests (host only).
 *
 * Ray-casts every pixel against a list of primitives and writes uint16 millimetres of planar
 * depth (camera-frame z), the same convention backproject.c reads (see qnx/eyes/geom.h). The
 * ground is just a big thin box. Primitive sizes follow shm.h: box w,d,h; cylinder r,r,h;
 * sphere r,r,r. c is the centre of the primitive in the bench frame; yaw turns a box about +Z.
 */
#ifndef WFS_SYNTH_H
#define WFS_SYNTH_H

#include <stdint.h>

#include "../../qnx/eyes/geom.h"

/* Beyond wfs_shape_e: a capsule, the segment c -> size swollen by yaw (an arm link: size holds
 * the far end of the segment and yaw the radius, to keep this struct small and its initialisers
 * short). */
#define SYNTH_CAPSULE 3u

typedef struct {
    uint32_t shape;       /* wfs_shape_e, or SYNTH_CAPSULE */
    double   size[3];
    double   c[3];
    double   yaw;         /* radians, boxes only */
} synth_prim_t;

/* Camera at eye looking at target, with +Z up in the picture. OpenCV axes (x right, y down). */
void synth_look_at(const double eye[3], const double target[3], wfs_pose_t *cam_to_bench);

/* Renders w x h pixels. ids (may be NULL) gets 0 for no hit, else primitive index + 1.
 * noise_sigma_m > 0 adds zero-mean uniform noise of that standard deviation to each depth,
 * drawn from a PRNG seeded with seed (same seed, same image). Misses and depths over 65 m
 * are written as 0. */
void synth_render_depth(uint16_t *depth_mm, uint8_t *ids, int w, int h,
                        const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                        const synth_prim_t *prims, int n, double noise_sigma_m, uint64_t seed);

/* Paints an RGB24 image from an id image (synth_render_depth's ids): pixel = colors[id - 1],
 * or colors[0] where id is 0. With stray != NULL, a pixel with a different id among its 8
 * neighbours is mixed half and half with stray, as a real sensor mixes at an edge. */
void synth_paint_rgb(uint8_t *rgb, const uint8_t *ids, int w, int h,
                     const uint8_t (*colors)[3], int ncolors, const uint8_t stray[3]);

/* Small deterministic PRNG for test scenes: uniform in [0, 1). */
double synth_rand(uint64_t *state);

#endif /* WFS_SYNTH_H */
