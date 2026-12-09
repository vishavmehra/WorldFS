/* qnx/eyes/rgbrec.h -- DET boxes of a depth-less frame to cluster records (pure glue logic).
 *
 * A real webcam sends JPEG only (framerec.h, has_depth 0). The whole frame goes to the model
 * (DETECT, coproc_proto.h), which answers with labelled boxes in pixels. The geometry is lane
 * L14c's frame_rgb_detect (frame_rgb.h): it casts each box onto the desk and writes the
 * tracker's detection with height_unknown set. This file does the two things around it that the
 * pure geometry leaves to the glue:
 *
 *   1. A box whose label sanitize_label turns into nothing is refused, before the geometry sees
 *      it. A label is text from a model and never a trusted name (I-11); a box the model could
 *      not name in plain words is no object to put in the scene.
 *   2. The tracker's detection becomes the cluster record wfs-scene reads.
 *
 * No OS call, no allocation, no state: tests/unit/test_eyes_rgbrec.c runs it on the host.
 */
#ifndef WFS_EYES_RGBREC_H
#define WFS_EYES_RGBREC_H

#include <stdint.h>

#include "coproc_proto.h"
#include "frame_rgb.h"
#include "framerec.h"
#include "ipc.h"
#include "cluster_block.h"

/* CONFIG-REQUEST: calibration, the height of the desk plane in the bench frame, metres. 0.0 is a
 * placeholder, not a measurement: the user measures it with the camera set up. A wrong value
 * moves every object along the camera rays. */
#define WFS_EYES_DESK_Z_M  0.0

/* CONFIG-REQUEST: calibration, the part of the desk objects may stand on, bench frame, metres.
 * PLACEHOLDER: the example desk of tests/unit/test_eyes_rgb_chain.c, not a measurement. A box whose
 * contact point is outside it is dropped by frame_rgb_detect. */
#define WFS_EYES_DESK_X0_M   0.20
#define WFS_EYES_DESK_Y0_M  (-0.30)
#define WFS_EYES_DESK_X1_M   0.70
#define WFS_EYES_DESK_Y1_M   0.30

/* Each DET box that has a nameable label and a usable footprint becomes one record (at most
 * cap, and at most WFS_COPROC_DET_MAX). Dropped, without a word: a box whose label is empty
 * after sanitize_label, and every box frame_rgb_detect drops (frame_rgb.h lists the reasons).
 * Returns the number of records written; 0 for a NULL argument, a record with depth, or a
 * header the geometry refuses. The record is a box (SHAPE_BOX) of the footprint's width in
 * both directions standing on z0_m, height_unknown set, no colour, label and confidence from
 * the box. */
uint32_t eyes_rgb_records(const framerec_t *rec, const wfs_coproc_det_t *dets, int ndets,
                          double z0_m, const wfs_desk_rect_t *desk, wfs_cluster_rec_t *recs,
                          uint32_t cap);

#endif /* WFS_EYES_RGBREC_H */
