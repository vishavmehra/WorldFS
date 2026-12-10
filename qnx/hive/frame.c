/* qnx/hive/frame.c -- machine names and the length-prefixed frame (pure; see hive.h). */
#include <string.h>

#include "hive.h"

int hive_id_valid(const char *s, size_t len) {
    if (s == NULL || len == 0 || len > WFS_HIVE_ID_MAX) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        int alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && !(i > 0 && (c == '.' || c == '-'))) {
            return 0;
        }
    }
    return s[len - 1] != '.';
}

int hive_frame_encode(uint8_t *out, size_t cap, const uint8_t *body, size_t body_len,
                      size_t *out_len) {
    if (out == NULL || body == NULL || out_len == NULL || body_len == 0 ||
        body_len > HIVE_BODY_MAX) {
        return HIVE_ERR_ARG;
    }
    if (cap < HIVE_FRAME_HDR + body_len) {
        return HIVE_ERR_SHORT;
    }
    memmove(out + HIVE_FRAME_HDR, body, body_len);       /* body may already sit at out + 2 */
    out[0] = (uint8_t)(body_len >> 8);
    out[1] = (uint8_t)body_len;
    *out_len = HIVE_FRAME_HDR + body_len;
    return HIVE_OK;
}

#define RX_COLLECTING 0u
#define RX_READY      1u
#define RX_BAD        2u

static size_t rx_body_len(const hive_rx_t *rx) {
    return (size_t)rx->buf[0] << 8 | rx->buf[1];
}

void hive_rx_init(hive_rx_t *rx) {
    rx->have = 0;
    rx->state = RX_COLLECTING;
}

int hive_rx_feed(hive_rx_t *rx, const uint8_t *in, size_t len, size_t *used) {
    size_t taken = 0;
    if (rx == NULL || used == NULL || (len > 0 && in == NULL)) {
        return HIVE_ERR_ARG;
    }
    *used = 0;
    if (rx->state != RX_COLLECTING) {
        return HIVE_ERR_STATE;
    }
    while (taken < len && rx->state == RX_COLLECTING) {
        if (rx->have < HIVE_FRAME_HDR) {                  /* the two length bytes, one by one */
            rx->buf[rx->have++] = in[taken++];
            if (rx->have == HIVE_FRAME_HDR) {
                size_t n = rx_body_len(rx);
                if (n == 0 || n > HIVE_BODY_MAX) {        /* refuse at once, before any body */
                    rx->state = RX_BAD;
                    *used = taken;
                    return HIVE_ERR_FORMAT;
                }
            }
        } else {
            size_t want = HIVE_FRAME_HDR + rx_body_len(rx) - rx->have;
            size_t take = len - taken < want ? len - taken : want;
            memcpy(rx->buf + rx->have, in + taken, take);
            rx->have += take;
            taken += take;
            if (rx->have == HIVE_FRAME_HDR + rx_body_len(rx)) {
                rx->state = RX_READY;
            }
        }
    }
    *used = taken;
    return rx->state == RX_READY ? HIVE_RX_FRAME : HIVE_RX_NEED;
}

uint8_t *hive_rx_body(hive_rx_t *rx) {
    return rx->state == RX_READY ? rx->buf + HIVE_FRAME_HDR : NULL;
}

size_t hive_rx_body_len(const hive_rx_t *rx) {
    return rx->state == RX_READY ? rx_body_len(rx) : 0;
}

void hive_rx_reset(hive_rx_t *rx) {
    hive_wipe(rx->buf, rx->have);                         /* a body may have been opened in place */
    rx->have = 0;
    rx->state = RX_COLLECTING;
}
