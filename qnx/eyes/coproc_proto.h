/* qnx/eyes/coproc_proto.h -- the QNX side of the coprocessor line protocol (docs/prompts.md 7).
 * Pure logic: C standard headers only, no sockets, no allocation. The socket glue (lane L8)
 * sends what coproc_format_*() writes and hands each received line to coproc_parse_*().
 *
 * Every reply is untrusted input (security pass: label sanitising in wfs-eyes). The parser
 * checks the whole line byte by byte against its length, never reads past len, never trusts a
 * terminator, and never passes reply text to a format string. A reply that does not fit the
 * grammar exactly is WFS_COPROC_KIND_BAD and fills nothing but the kind.
 *
 * What the parser does NOT do: it does not make the label a legal file name. The label comes
 * back as printable ASCII without spaces, at most WFS_LABEL_MAX bytes, and may still be "../x"
 * or "a/b". The glue must pass it through sanitize_make_name() before it names anything.
 *
 * The wire strings are pinned to host/coproc/server.py by tests/unit/test_coproc_proto.c, which
 * uses the exact lines that server emits and accepts.
 */
#ifndef WFS_COPROC_PROTO_H
#define WFS_COPROC_PROTO_H
#include <stddef.h>
#include <stdint.h>

#include "config.h"

/* ---- reply kinds. BAD is 0 so a zeroed struct is never mistaken for an answer. ---------- */
#define WFS_COPROC_KIND_BAD   0   /* did not parse, wrong id, or a field out of range */
#define WFS_COPROC_KIND_OK    1   /* OK <id> <label> <conf> <fragile> <mass_kg|-> */
#define WFS_COPROC_KIND_NONE  2   /* NONE <id>: no answer for this object */
#define WFS_COPROC_KIND_ERR   3   /* ERR <reason>: the server refused the request line */

/* CONFIG-REQUEST: move to config.h. Largest mass_kg a reply may state. The arm lifts
 * WFS_ARM_PAYLOAD_KG (3 kg) and a model may truthfully say a thing is heavier; the referee
 * then refuses the move. 50 kg is about 16 times the payload: it keeps every honest estimate
 * of a bench-top object and rejects garbage such as 1e9. */
#define WFS_COPROC_MASS_MAX_KG  50.0

/* Wire limits. These mirror host/coproc/server.py (named after the constant there); they are
 * facts of the protocol, not tunables, and changing one means changing both sides. */
#define WFS_COPROC_REQ_MAX    1024u              /* MAX_LINE: request line with its newline */
#define WFS_COPROC_PNG_MAX    (1u << 20)         /* MAX_PAYLOAD: bytes after a LABEL line */
#define WFS_COPROC_ID_MAX     999999999u         /* INT_RE: at most 9 digits */
#define WFS_COPROC_COLOR_MAX  24u                /* COLOR_RE: at most 24 characters */
#define WFS_COPROC_REPLY_MAX  256u               /* longest reply line the parser will look at */
#define WFS_COPROC_MODE_MAX   15u                /* longest mode word in a PONG */

/* DETECT limits (the whole-frame verb for a camera without depth). Same rule: facts of the
 * protocol, pinned with lane L17's server, not tunables. DET_MAX and FRAME_MAX are plain ints so
 * they compare with the ints of the API; JPEG_MAX is unsigned like the byte count it limits. */
#define WFS_COPROC_JPEG_MAX   1048576u           /* bytes after a DETECT line: 1..1 MiB */
#define WFS_COPROC_DET_MAX    16                 /* most DET lines in one reply: k is 0..16 */
#define WFS_COPROC_FRAME_MAX  4096               /* frame width and height, pixels: 1..4096 */

typedef struct {
    uint32_t id;                    /* echoed request id; 0 for ERR */
    int kind;                       /* WFS_COPROC_KIND_* */
    char label[WFS_LABEL_MAX + 1];  /* OK: the label, NUL-terminated. ERR: the start of the
                                       reason, for the log only. Never a trusted name. */
    double conf;                    /* OK: confidence clamped to 0..1 */
    int fragile;                    /* OK: 0 or 1 */
    int has_mass;                   /* OK: 1 if the reply gave a mass */
    double mass_kg;                 /* OK and has_mass: 0 < mass_kg <= WFS_COPROC_MASS_MAX_KG */
} wfs_coproc_label_t;

/* First line of the reply to a DETECT request. */
typedef struct {
    uint32_t id;                    /* echoed request id; 0 for ERR */
    int kind;                       /* WFS_COPROC_KIND_*; OK means "DETS <id> <k>" */
    int k;                          /* OK: how many DET lines follow, 0..WFS_COPROC_DET_MAX */
    char reason[WFS_LABEL_MAX + 1]; /* ERR: the start of the reason, for the log only */
} wfs_coproc_dets_t;

/* One "DET" line: a labelled box in frame pixels. */
typedef struct {
    uint32_t id;                    /* echoed request id */
    int kind;                       /* WFS_COPROC_KIND_OK, or _BAD with everything else zero */
    int index;                      /* i, as numbered by the server: 0..k-1 */
    char label[WFS_LABEL_MAX + 1];  /* NUL-terminated printable text. Never a trusted name. */
    double conf;                    /* 0..1, as sent (not clamped: out of range is BAD) */
    int x0, y0, x1, y1;             /* 0 <= x0 < x1 <= w, 0 <= y0 < y1 <= h */
} wfs_coproc_det_t;

typedef struct {
    char mode[WFS_COPROC_MODE_MAX + 1];   /* "replay", "local" or "hosted" */
    int rp1, rp3, rp4;                    /* prompt versions the server runs (rule R-7) */
} wfs_coproc_pong_t;

/* Writes "PING\n". Returns the length written (not counting the NUL), or -1 if out_sz is
 * too small. */
int coproc_format_ping(char *out, size_t out_sz);

/* Converts wfs_object_t.size (shm.h: box w,d,h; cylinder r,r,h; sphere r,r,r) to the full
 * bounding extents the LABEL line carries (decision D-88): box unchanged, cylinder 2r,2r,h,
 * sphere 2r,2r,2r. shape is a wfs_shape_e value (the field is a uint32_t). out may be the same
 * array as size. Returns 0, or -1 if shape is unknown, a size is negative or not finite, or a
 * radius is so large that its double is not finite; then out is {0,0,0}. Success means every
 * out value is finite. The glue calls this, then coproc_format_label(), so the conversion lives
 * in one place. */
int coproc_sizes_from_shape(uint32_t shape, const double size[3], double out[3]);

/* Writes the request line "LABEL <id> <cls> <sx> <sy> <sz> <color> <png_len>\n" (sizes in
 * metres, "%.3f", full bounding extents: see coproc_sizes_from_shape). The caller sends
 * png_len bytes of PNG after it.
 * Returns the length written, or -1 if: out_sz is too small; id is above
 * WFS_COPROC_ID_MAX; cls is not one of box, cylinder, sphere, other (the shape words the
 * server accepts); color is not 1..WFS_COPROC_COLOR_MAX characters of [a-z0-9-]; a size is
 * negative or not finite; png_len is above WFS_COPROC_PNG_MAX; or the line would exceed
 * WFS_COPROC_REQ_MAX. On -1 the buffer holds an empty string if out_sz > 0. */
int coproc_format_label(char *out, size_t out_sz, uint32_t id, const char *cls,
                        const double size_m[3], const char *color, size_t png_len);

/* Parses one reply line to a LABEL request. line need not be NUL-terminated; len is its length
 * including an optional single trailing "\n" or "\r\n". want_id is the id that was sent.
 * Accepts exactly:
 *     OK <id> <label> <conf> <fragile 0|1> <mass_kg|->     fields separated by one space
 *     NONE <id>
 *     ERR <reason>
 * Returns the kind, which is also stored in out->kind. Anything else is WFS_COPROC_KIND_BAD:
 * an id other than want_id (OK and NONE); an empty, over-long or non-printable line (anything
 * outside 0x20..0x7E, so NUL, tabs and a stray CR); empty, extra or missing fields; a label
 * over WFS_LABEL_MAX; a conf that is not a finite number (a finite one is clamped to 0..1);
 * a fragile other than 0 or 1; a mass that is neither "-" nor finite in
 * (0, WFS_COPROC_MASS_MAX_KG]. out is zeroed first, so a BAD reply leaves nothing behind. */
int coproc_parse_label_reply(const char *line, size_t len, uint32_t want_id,
                             wfs_coproc_label_t *out);

/* Writes the request line "DETECT <id> <w> <h> <n>\n": the frame is w x h pixels and n bytes of
 * JPEG follow the line (the caller sends them). Returns the length written, or -1 if: cap is too
 * small; id is above WFS_COPROC_ID_MAX; w or h is outside 1..WFS_COPROC_FRAME_MAX; or n is
 * outside 1..WFS_COPROC_JPEG_MAX. On -1 the buffer holds an empty string if cap > 0. */
int coproc_format_detect(char *buf, size_t cap, uint32_t id, int w, int h, uint32_t n);

/* Parses the first line of the reply to DETECT. Same line rules as coproc_parse_label_reply
 * (line need not be NUL-terminated; len includes an optional "\n" or "\r\n"; only printable
 * ASCII; fields separated by one space). Accepts exactly:
 *     DETS <id> <k>        k is a canonical decimal 0..WFS_COPROC_DET_MAX; k DET lines follow
 *     NONE <id>            no answer (model unavailable, no cache entry)
 *     ERR <reason>
 * Returns the kind, also stored in out->kind: OK (with out->k), NONE, ERR or BAD. BAD covers a
 * wrong id, k above WFS_COPROC_DET_MAX, a k that is not canonical decimal, and missing or extra
 * fields. out is zeroed first, so a BAD reply leaves nothing behind. */
int coproc_parse_dets_head(const char *line, size_t len, uint32_t want_id,
                           wfs_coproc_dets_t *out);

/* Parses one line of a DETS reply:
 *     DET <id> <i> <label> <conf> <x0> <y0> <x1> <y1>
 * want_id is the id sent, want_i the index this line must carry (0 for the first line after the
 * head, then 1, 2 ...), w and h the frame size sent in the request. Returns WFS_COPROC_KIND_OK
 * and fills out, or WFS_COPROC_KIND_BAD with out zeroed. BAD is: the wrong id or index; a field
 * that is not a canonical decimal (i and the four coordinates); a label over WFS_LABEL_MAX; a
 * conf that is not finite or lies outside 0..1 (it is NOT clamped); a box outside the frame,
 * or with x0 >= x1 or y0 >= y1; a missing or extra field; w or h outside 1..WFS_COPROC_FRAME_MAX.
 * conf is a number written with digits, '.', 'e', 'E', '+' and '-' only, at most 24 characters.
 * The label is printable ASCII without spaces and may still be "../x": pass it through
 * sanitize_make_name() before it names anything.
 *
 * The count is the glue's job (lane L8). It reads the head, then exactly k DET lines with
 * want_i = 0..k-1. The reply as a whole is BAD, and every box dropped, if any line is BAD or fewer
 * than k lines arrive before the timeout; a line after the k-th is not part of this reply. */
int coproc_parse_det_line(const char *line, size_t len, uint32_t want_id, uint32_t want_i,
                          int w, int h, wfs_coproc_det_t *out);

/* Parses "PONG <mode> rp1=<n>,rp3=<n>,rp4=<n>" (the token the server emits, keys in this
 * order, each n a decimal number of 1..6 digits above 0). Same line rules as above. Returns 0
 * and fills out, or -1 (out zeroed) for anything else. */
int coproc_parse_pong(const char *line, size_t len, wfs_coproc_pong_t *out);

/* 1 if the reply names the object and may be applied: kind OK and conf >= WFS_LABEL_CONF_MIN
 * (docs/prompts.md 1.2). 0 for NULL, NONE, ERR, BAD or a low confidence. */
int coproc_label_usable(const wfs_coproc_label_t *l);

#endif /* WFS_COPROC_PROTO_H */
