/* qnx/eyes/intake_colour.c -- see intake_colour.h. Pure. */
#include "intake_colour.h"

int eyes_colour_decode(const uint8_t *jpeg, size_t n, jpeg_scratch_t *s, uint8_t *rgb,
                       size_t rgb_cap, uint32_t hdr_w, uint32_t hdr_h, int has_depth,
                       const uint8_t **out) {
    uint32_t w = 0, h = 0;
    if (out == NULL) {
        return EYES_COLOUR_REFUSE;
    }
    *out = NULL;
    if (jpeg_decode(jpeg, n, s, rgb, rgb_cap, &w, &h) == JPEG_OK) {
        if (w != hdr_w || h != hdr_h) {
            return EYES_COLOUR_REFUSE;
        }
        *out = rgb;
        return EYES_COLOUR_RGB;
    }
    /* A decode error: whatever is in rgb is not used. The size the file's own header gives is
     * still checked, so a short or damaged JPEG of another size does not slip through as "no
     * colour" (jpeg_peek_size reads the frame header only). */
    w = 0;
    h = 0;
    if (jpeg_peek_size(jpeg, n, &w, &h) == JPEG_OK) {
        return (w == hdr_w && h == hdr_h) ? EYES_COLOUR_NONE : EYES_COLOUR_REFUSE;
    }
    return has_depth ? EYES_COLOUR_NONE : EYES_COLOUR_REFUSE;
}
