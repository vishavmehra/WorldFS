/* qnx/armdrv/hw_proto.c -- wire frames of the serial servo bus (pure). See hw_proto.h. */
#include "hw_proto.h"

#include <string.h>

uint8_t hw_checksum(const uint8_t *p, size_t n) {
    unsigned s = 0;
    for (size_t i = 0; i < n; i++) s += p[i];
    return (uint8_t)~s;
}

size_t hw_enc_frame(uint8_t id, uint8_t instr, const uint8_t *params, size_t nparams,
                    uint8_t *out, size_t cap) {
    if (out == NULL || nparams > HW_PARAM_MAX || (nparams > 0 && params == NULL)) return 0;
    if (id == HW_HEADER_BYTE || cap < nparams + 6) return 0;
    out[0] = HW_HEADER_BYTE;
    out[1] = HW_HEADER_BYTE;
    out[2] = id;
    out[3] = (uint8_t)(nparams + 2);
    out[4] = instr;
    if (nparams > 0) memcpy(out + 5, params, nparams);
    out[5 + nparams] = hw_checksum(out + 2, 3 + nparams);
    return nparams + 6;
}

size_t hw_enc_ping(uint8_t id, uint8_t *out, size_t cap) {
    return hw_enc_frame(id, HW_INSTR_PING, NULL, 0, out, cap);
}

size_t hw_enc_read(uint8_t id, uint8_t addr, uint8_t nbytes, uint8_t *out, size_t cap) {
    if (nbytes == 0) return 0;
    const uint8_t params[2] = { addr, nbytes };
    return hw_enc_frame(id, HW_INSTR_READ, params, sizeof params, out, cap);
}

size_t hw_enc_write(uint8_t id, uint8_t addr, const uint8_t *data, size_t n,
                    uint8_t *out, size_t cap) {
    uint8_t params[HW_PARAM_MAX];
    if (n == 0 || n + 1 > HW_PARAM_MAX || data == NULL) return 0;
    params[0] = addr;
    memcpy(params + 1, data, n);
    return hw_enc_frame(id, HW_INSTR_WRITE, params, n + 1, out, cap);
}

size_t hw_enc_sync_write(uint8_t addr, uint8_t each, const uint8_t *ids, const uint8_t *data,
                         size_t n, uint8_t *out, size_t cap) {
    uint8_t params[HW_PARAM_MAX];
    if (n == 0 || each == 0 || ids == NULL || data == NULL) return 0;
    if (2 + n * (1u + each) > HW_PARAM_MAX) return 0;
    params[0] = addr;
    params[1] = each;
    size_t k = 2;
    for (size_t i = 0; i < n; i++) {
        if (ids[i] > HW_ID_MAX) return 0;
        params[k++] = ids[i];
        memcpy(params + k, data + i * each, each);
        k += each;
    }
    return hw_enc_frame(HW_ID_BROADCAST, HW_INSTR_SYNC_WRITE, params, k, out, cap);
}

int32_t hw_signmag(uint16_t v, unsigned sign_bit) {
    if (sign_bit == 0 || sign_bit > 15) return (int32_t)v;
    int32_t mag = (int32_t)(v & ((1u << sign_bit) - 1u));
    return (v & (1u << sign_bit)) ? -mag : mag;
}

void hw_parser_init(hw_parser_t *p) {
    memset(p, 0, sizeof *p);
    p->st = HW_P_H0;
}

static hw_parse_e finish(hw_parser_t *p, uint8_t byte) {
    p->st = HW_P_H0;
    const uint8_t want = (uint8_t)~p->sum;
    if (want == byte) {
        p->n_frames++;
        return HW_PARSE_FRAME;
    }
    p->n_bad_cksum++;
    return HW_PARSE_BAD_CKSUM;
}

hw_parse_e hw_parser_feed(hw_parser_t *p, uint8_t byte) {
    switch (p->st) {
    case HW_P_H0:
        if (byte == HW_HEADER_BYTE) p->st = HW_P_H1;
        else p->n_skipped++;
        return HW_PARSE_NONE;
    case HW_P_H1:
        if (byte == HW_HEADER_BYTE) {
            p->st = HW_P_ID;
        } else {
            p->st = HW_P_H0;
            p->n_skipped++;
        }
        return HW_PARSE_NONE;
    case HW_P_ID:
        if (byte == HW_HEADER_BYTE) return HW_PARSE_NONE;   /* a third 0xFF: still the header */
        p->id = byte;
        p->sum = byte;
        p->st = HW_P_LEN;
        return HW_PARSE_NONE;
    case HW_P_LEN:
        if (byte < 2 || byte > HW_PARAM_MAX + 2) {
            p->st = HW_P_H0;
            p->n_bad_len++;
            return HW_PARSE_BAD_LEN;
        }
        p->len = byte;
        p->sum = (uint8_t)(p->sum + byte);
        p->np = 0;
        p->st = HW_P_ERR;
        return HW_PARSE_NONE;
    case HW_P_ERR:
        p->err = byte;
        p->sum = (uint8_t)(p->sum + byte);
        p->st = (p->len == 2) ? HW_P_CK : HW_P_PARAM;
        return HW_PARSE_NONE;
    case HW_P_PARAM:
        p->params[p->np++] = byte;
        p->sum = (uint8_t)(p->sum + byte);
        if (p->np == p->len - 2) p->st = HW_P_CK;
        return HW_PARSE_NONE;
    case HW_P_CK:
        return finish(p, byte);
    }
    p->st = HW_P_H0;      /* unreachable with a valid state; a corrupt one restarts the decoder */
    return HW_PARSE_NONE;
}
