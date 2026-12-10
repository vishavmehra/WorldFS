/* qnx/eyes/intake_colour.h -- what the colour section of a frame record may be used for (pure).
 *
 * SEC-89. The record header says how big the picture is (hdr.width, hdr.height) and every pixel
 * coordinate downstream (the back-projection, the crops, the DET boxes the model returns) is read
 * against that size. A JPEG that is another size would put them on the wrong pixels. So:
 *
 *   - the JPEG decodes and is the header's size:   EYES_COLOUR_RGB, *out is the decoded picture;
 *   - the JPEG does not decode, or its decoded picture cannot be trusted: *out is NULL and the
 *     bytes in the picture buffer are never used, even if the decoder wrote part of them;
 *   - the JPEG's size, from its own frame header, is not the header's: EYES_COLOUR_REFUSE.
 *
 * No OS call, no allocation: tests/unit/test_eyes_intake_colour.c runs it on the host. */
#ifndef WFS_EYES_INTAKE_COLOUR_H
#define WFS_EYES_INTAKE_COLOUR_H

#include <stddef.h>
#include <stdint.h>

#include "jpeg.h"

#define EYES_COLOUR_RGB      0   /* decoded, and the size of the header */
#define EYES_COLOUR_NONE     1   /* no colour; the frame may go on without it */
#define EYES_COLOUR_REFUSE (-1)  /* the frame is not to be used */

/* Decodes jpeg[0..n) into rgb (rgb_cap bytes, RGB888, stride 3 * width) and checks its size
 * against hdr_w x hdr_h. *out is rgb or NULL.
 *
 *   decode ok, size equal                    EYES_COLOUR_RGB
 *   decode ok, size different                EYES_COLOUR_REFUSE
 *   decode failed, size readable and equal   EYES_COLOUR_NONE   (rgb ignored)
 *   decode failed, size readable, different  EYES_COLOUR_REFUSE
 *   decode failed, size not readable         EYES_COLOUR_NONE when the record has depth (the
 *                                            geometry does not need the colour), else
 *                                            EYES_COLOUR_REFUSE: a frame with no depth and no
 *                                            readable picture has nothing to go on. */
int eyes_colour_decode(const uint8_t *jpeg, size_t n, jpeg_scratch_t *s, uint8_t *rgb,
                       size_t rgb_cap, uint32_t hdr_w, uint32_t hdr_h, int has_depth,
                       const uint8_t **out);

#endif /* WFS_EYES_INTAKE_COLOUR_H */
