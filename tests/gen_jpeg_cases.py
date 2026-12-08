"""Generate tests/unit/jpeg_cases.gen.h: JPEG files made by Pillow plus Pillow's own decode of them.

Run from the repository root:  python tests/gen_jpeg_cases.py
Fixed seed, so the output is byte for byte the same on the same Pillow (the header is committed).
The C decoder (qnx/eyes/jpeg.c) is checked against the pixels stored here, which Pillow gets from
libjpeg-turbo ("islow" inverse DCT, fancy chroma upsampling) decoding the very same bytes.

Cases: small images at odd sizes, every sampling layout, grey, four qualities, custom Huffman
tables (optimize), restart markers, APPn/COM segments, and one 640 x 480 image shaped like a
render (expected pixels stored every 8th pixel in each direction, to keep the file small).
Also two files the decoder must refuse (progressive, CMYK) and the 104-byte header of one frame
record, packed with the format string camera.py / bridges.py use ("<IHHHHIQII4f7d").

Binary data is written as hex strings; the header carries its own decoder, jc_unhex().
"""
import io
import math
import pathlib
import struct
import sys

import numpy as np
from PIL import Image
import PIL

SEED = 20261208
OUT = pathlib.Path(__file__).resolve().parent / "unit" / "jpeg_cases.gen.h"

# Case classes. The C test sets one tolerance per class; keep in step with test_jpeg_decode.c.
CLS_EXACT = 0    # grey and 4:4:4: nothing is upsampled, so the decode should match bit for bit
CLS_SMOOTH = 1   # 4:2:2 and 4:2:0 on smooth content: only the chroma interpolation differs
CLS_LOWQ = 2     # the same at quality 10, where chroma blocks differ by large steps
CLS_EDGE = 3     # 4:2:0 with hard colour edges (the render-like image)
CLS_NAMES = ["EXACT", "SMOOTH", "LOWQ", "EDGE"]

SIZES = [(1, 1), (7, 5), (17, 9), (33, 17), (64, 48)]
SUBSAMPLING = {"444": 0, "422": 1, "420": 2}


def smooth(w, h):
    """Gentle gradients with slopes of about 2 levels per pixel at most, at every size."""
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float64)
    r = 100 + 1.8 * xx + 25 * np.sin(0.15 * yy)
    g = 180 - 1.6 * yy + 20 * np.cos(0.11 * xx)
    b = 90 + 0.02 * xx * yy + 40 * np.sin(0.07 * (xx + yy))
    return np.clip(np.rint(np.dstack([r, g, b])), 0, 255).astype(np.uint8)


def noisy(w, h, rng):
    """Gradients plus per-pixel noise, a hard-edged box and a diagonal: many large AC terms."""
    a = smooth(w, h).astype(np.int32)
    a += rng.integers(-24, 25, size=a.shape)
    a[h // 4: h // 2 + 1, w // 3: 2 * w // 3 + 1] = (230, 40, 60)
    for i in range(min(w, h)):
        a[min(h - 1, i * h // max(1, min(w, h))), min(w - 1, i)] = (10, 250, 10)
    return np.clip(a, 0, 255).astype(np.uint8)


def render_like(w, h):
    """A bench seen from above: shaded floor, a darker table band and a few solid shapes."""
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float64)
    a = np.dstack([150 + 0.04 * xx - 0.03 * yy, 148 + 0.02 * xx, 140 - 0.02 * yy])
    table = (yy > 0.30 * h) & (yy < 0.85 * h) & (xx > 0.08 * w) & (xx < 0.92 * w)
    a[table] = np.dstack([110 + 0.03 * xx, 90 + 0.02 * yy, 70 + 0 * xx])[table]
    box = (xx > 120) & (xx < 220) & (yy > 200) & (yy < 280)       # red box, shaded
    a[box] = np.dstack([200 - 0.15 * (xx - 120), 40 + 0 * xx, 40 + 0 * xx])[box]
    cyl = (xx - 330) ** 2 + (yy - 250) ** 2 < 45 ** 2             # green cylinder from above
    a[cyl] = np.dstack([30 + 0 * xx, 150 + 0.4 * (yy - 205), 60 + 0 * xx])[cyl]
    sph = (xx - 450) ** 2 + (yy - 300) ** 2 < 32 ** 2             # blue sphere, radial shading
    rr = np.sqrt((xx - 450) ** 2 + (yy - 300) ** 2)
    a[sph] = np.dstack([40 + 0 * xx, 70 + 0 * xx, 220 - 2.5 * rr])[sph]
    grip = (xx > 500) & (xx < 540) & (yy > 120) & (yy < 330)      # grey gripper bar
    a[grip] = 90
    return np.clip(np.rint(a), 0, 255).astype(np.uint8)


def encode(rgb, mode, quality, **opts):
    im = Image.fromarray(rgb)
    kw = {"format": "JPEG", "quality": quality}
    if mode == "gray":
        im = im.convert("L")
    else:
        kw["subsampling"] = SUBSAMPLING[mode]
    kw.update(opts)
    buf = io.BytesIO()
    im.save(buf, **kw)
    return buf.getvalue()


def pillow_decode(jpeg):
    im = Image.open(io.BytesIO(jpeg))
    im.load()
    return np.asarray(im.convert("RGB"))


def markers(jpeg):
    """Marker codes in the header part, up to SOS."""
    out, i = [], 2
    while i + 4 <= len(jpeg):
        assert jpeg[i] == 0xFF
        m = jpeg[i + 1]
        out.append(m)
        if m == 0xDA:
            break
        i += 2 + ((jpeg[i + 2] << 8) | jpeg[i + 3])
    return out


def sof_sampling(jpeg):
    i = 2
    while True:
        m = jpeg[i + 1]
        if m in (0xC0, 0xC2):
            n = jpeg[i + 9]
            return m, [(jpeg[i + 11 + 3 * k] >> 4, jpeg[i + 11 + 3 * k] & 15) for k in range(n)]
        i += 2 + ((jpeg[i + 2] << 8) | jpeg[i + 3])


def hex_lines(data, indent="    ", per_line=48):
    h = data.hex()
    step = per_line * 2
    parts = [h[i:i + step] for i in range(0, len(h), step)] or [""]
    return "\n".join(f'{indent}"{p}"' for p in parts)


def build_cases(rng):
    """(name, cls, w, h, step, jpeg, expected rgb as stored)."""
    spec = []     # (name, w, h, mode, quality, kind, opts)
    for (w, h) in SIZES:
        for mode in ("444", "422", "420", "gray"):
            kind = "noisy" if mode in ("444", "gray") else "smooth"
            spec.append((f"{mode}_q85_{w}x{h}", w, h, mode, 85, kind, {}))
    for q in (10, 50, 100):
        spec.append((f"444_q{q}_33x17", 33, 17, "444", q, "noisy", {}))
        spec.append((f"420_q{q}_33x17", 33, 17, "420", q, "smooth", {}))
    for mode in ("444", "422", "420", "gray"):
        kind = "noisy" if mode in ("444", "gray") else "smooth"
        spec.append((f"{mode}_q85_opt_33x17", 33, 17, mode, 85, kind, {"optimize": True}))
    spec.append(("444_q85_rst3_33x17", 33, 17, "444", 85, "noisy", {"restart_marker_blocks": 3}))
    spec.append(("420_q85_rstrow_64x48", 64, 48, "420", 85, "smooth", {"restart_marker_rows": 1}))
    spec.append(("gray_q85_rst1_17x9", 17, 9, "gray", 85, "noisy", {"restart_marker_blocks": 1}))
    spec.append(("444_q85_app_com_33x17", 33, 17, "444", 85, "noisy",
                 {"comment": b"WorldFS test comment", "exif": b"Exif\x00\x00" + bytes(24),
                  "icc_profile": bytes(range(60))}))
    cases = []
    for (name, w, h, mode, q, kind, opts) in spec:
        rgb = noisy(w, h, rng) if kind == "noisy" else smooth(w, h)
        jpeg = encode(rgb, mode, q, **opts)
        exp = pillow_decode(jpeg)
        if mode in ("444", "gray"):
            cls = CLS_EXACT
        else:
            cls = CLS_LOWQ if q == 10 else CLS_SMOOTH
        check_layout(name, jpeg, mode, opts)
        cases.append((name, cls, w, h, 1, jpeg, exp))
    for mode, cls in (("420", CLS_EDGE), ("444", CLS_EXACT)):
        rgb = render_like(640, 480)
        jpeg = encode(rgb, mode, 85)
        exp = pillow_decode(jpeg)
        check_layout(f"{mode}_q85_640x480", jpeg, mode, {})
        cases.append((f"{mode}_q85_640x480", cls, 640, 480, 8, jpeg, exp[::8, ::8]))
    return cases


def check_layout(name, jpeg, mode, opts):
    """The file must be what the case name says, or the test would prove less than it claims."""
    m, samp = sof_sampling(jpeg)
    assert m == 0xC0, f"{name}: not baseline"
    want = {"444": [(1, 1)] * 3, "422": [(2, 1), (1, 1), (1, 1)], "420": [(2, 2), (1, 1), (1, 1)],
            "gray": [(1, 1)]}[mode]
    assert samp == want, f"{name}: sampling {samp}"
    has_dri = 0xDD in markers(jpeg)
    assert has_dri == any(k.startswith("restart") for k in opts), f"{name}: DRI {has_dri}"
    if opts.get("optimize"):
        assert markers(jpeg).count(0xC4) >= (1 if mode == "gray" else 2)


def record_header(jpeg_len):
    """The header camera.py would send: bridges.pack_frame, '<IHHHHIQII4f7d', 104 bytes."""
    fy = (480 / 2) / math.tan(math.radians(45.0) / 2)
    f32 = lambda v: struct.unpack("<f", struct.pack("<f", v))[0]
    intr = (f32(fy), f32(fy), f32(319.5), f32(239.5))
    pos = (0.35, -0.12, 0.85)
    quat = (0.5, 0.5, -0.5, 0.5)
    seq, t_ns = 4242, 1234567890123
    head = struct.pack("<IHHHHIQII4f7d", 0x46534657, 1, 0x1 | 0x4, 640, 480, seq, t_ns,
                       jpeg_len, 640 * 480 * 2, *intr, *pos, *quat)
    assert len(head) == 104
    return head, seq, t_ns, intr, pos, quat


def negative_files(rng):
    rgb = noisy(33, 17, rng)
    buf = io.BytesIO()
    Image.fromarray(rgb).save(buf, "JPEG", quality=85, subsampling=0, progressive=True)
    prog = buf.getvalue()
    assert sof_sampling(prog)[0] == 0xC2
    buf = io.BytesIO()
    Image.fromarray(rgb).convert("CMYK").save(buf, "JPEG", quality=85)
    cmyk = buf.getvalue()
    return prog, cmyk


def main():
    rng = np.random.default_rng(SEED)
    cases = build_cases(rng)
    prog, cmyk = negative_files(rng)
    big = next(c for c in cases if c[0] == "420_q85_640x480")
    head, seq, t_ns, intr, pos, quat = record_header(len(big[5]))

    o = []
    o.append(f"""/* GENERATED by tests/gen_jpeg_cases.py (seed {SEED}), do not edit.
 * Pillow {PIL.__version__}, libjpeg-turbo, decoding with its defaults (islow IDCT, fancy upsampling).
 * Each case is a JPEG and the RGB888 pixels Pillow decodes from it, both as hex strings. Expected
 * pixels are stored every `step` pixels in each direction (step 1 = all of them), row-major,
 * ceil(w / step) x ceil(h / step) x 3 bytes. Classes: {", ".join(f"{i} {n}" for i, n in enumerate(CLS_NAMES))}. */
#ifndef WFS_JPEG_CASES_GEN_H
#define WFS_JPEG_CASES_GEN_H

#include <stddef.h>
#include <stdint.h>

#define JC_CLS_EXACT  {CLS_EXACT}
#define JC_CLS_SMOOTH {CLS_SMOOTH}
#define JC_CLS_LOWQ   {CLS_LOWQ}
#define JC_CLS_EDGE   {CLS_EDGE}

typedef struct {{
    const char *name;
    int cls;
    unsigned w, h, step;
    const char *jpeg_hex;
    const char *rgb_hex;
}} jc_case_t;

static inline int jc_hexval(char c) {{
    return c <= '9' ? c - '0' : c - 'a' + 10;
}}

/* Decodes a hex string into at most cap bytes; returns the byte count. */
static inline size_t jc_unhex(const char *s, uint8_t *out, size_t cap) {{
    size_t n = 0;
    while (s[0] != 0 && s[1] != 0 && n < cap) {{
        out[n++] = (uint8_t)((jc_hexval(s[0]) << 4) | jc_hexval(s[1]));
        s += 2;
    }}
    return n;
}}
""")
    for i, (name, cls, w, h, step, jpeg, exp) in enumerate(cases):
        o.append(f"static const char jc_{i}_jpeg[] =\n{hex_lines(jpeg)};")
        o.append(f"static const char jc_{i}_rgb[] =\n{hex_lines(np.ascontiguousarray(exp).tobytes())};")
    o.append(f"\n#define JC_NCASES {len(cases)}\nstatic const jc_case_t JC_CASES[JC_NCASES] = {{")
    for i, (name, cls, w, h, step, jpeg, exp) in enumerate(cases):
        o.append(f'    {{"{name}", {cls}, {w}, {h}, {step}, jc_{i}_jpeg, jc_{i}_rgb}},')
    o.append("};\n")
    o.append(f"/* Files the decoder must refuse. */\nstatic const char jc_progressive_hex[] =\n"
             f"{hex_lines(prog)};\nstatic const char jc_cmyk_hex[] =\n{hex_lines(cmyk)};\n")
    o.append(f"""/* One frame record header as camera.py packs it, struct '<IHHHHIQII4f7d' (104 bytes). The
 * record the tests build is this header, then the JPEG of case "420_q85_640x480", then
 * JC_REC_DEPTH_LEN bytes of depth (made by the test; the header only carries the size). */
#define JC_REC_SEQ        {seq}u
#define JC_REC_T_NS       {t_ns}ull
#define JC_REC_COLOR_LEN  {len(big[5])}u
#define JC_REC_DEPTH_LEN  {640 * 480 * 2}u
static const double JC_REC_FX = {intr[0]!r}, JC_REC_FY = {intr[1]!r};
static const double JC_REC_CX = {intr[2]!r}, JC_REC_CY = {intr[3]!r};
static const double JC_REC_P[3] = {{{pos[0]!r}, {pos[1]!r}, {pos[2]!r}}};
static const double JC_REC_Q[4] = {{{quat[0]!r}, {quat[1]!r}, {quat[2]!r}, {quat[3]!r}}};
static const char jc_rec_hdr_hex[] =
{hex_lines(head)};

#endif /* WFS_JPEG_CASES_GEN_H */
""")
    text = "\n".join(o)
    OUT.write_text(text, newline="\n")
    print(f"wrote {OUT} ({len(text)} bytes, {len(cases)} cases)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
