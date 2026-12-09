"""Bottles, vial, can and apple. Runs inside Blender. No text, no logos: labels are plain bands.

Same rules as parts.py: one material per part, each part inside the class envelope.
"""
import math

import geo as g


def oil_bottle(env):
    body_pts = [(0, -0.0500), (0.0262, -0.0500), (0.0287, -0.0487), (0.0297, -0.0455),
                (0.0297, 0.0060), (0.0292, 0.0140), (0.0275, 0.0210), (0.0245, 0.0270),
                (0.0205, 0.0305), (0.0165, 0.0325), (0.0155, 0.0335), (0.0155, 0.0400),
                (0, 0.0400)]
    body = g.lathe(body_pts, "oil_body", 72)
    label = g.lathe([(0, -0.0320), (0.0296, -0.0320), (0.0300, -0.0316), (0.0300, 0.0016),
                     (0.0296, 0.0020), (0, 0.0020)], "oil_label", 72)
    cap = g.lathe([(0, 0.0320), (0.0182, 0.0320), (0.0190, 0.0328), (0.0190, 0.0488),
                   (0.0184, 0.0496), (0.0180, 0.0500), (0, 0.0500)], "oil_cap", 96,
                  radial=lambda t: 1.0 + 0.016 * math.cos(24 * t))
    return {"oil_body": (g.shade(body), False), "oil_label": (g.shade(label), False),
            "oil_cap": (g.shade(cap, 50), False)}


def vial(env):
    glass = g.lathe([(0, -0.0300), (0.0095, -0.0300), (0.0115, -0.0285), (0.0125, -0.0250),
                     (0.0125, 0.0120), (0.0117, 0.0155), (0.0105, 0.0175), (0.0105, 0.0200),
                     (0, 0.0200)], "vial_glass", 48)
    liquid = g.lathe([(0, -0.0275), (0.0100, -0.0275), (0.0108, -0.0262), (0.0108, 0.0035),
                      (0.0100, 0.0042), (0, 0.0032)], "vial_liquid", 48)
    cap = g.lathe([(0, 0.0135), (0.0118, 0.0135), (0.0124, 0.0145), (0.0124, 0.0165),
                   (0.0119, 0.0170), (0.0119, 0.0288), (0.0114, 0.0300), (0, 0.0300)],
                  "vial_cap", 48)
    return {"vial_glass": (g.shade(glass), False), "vial_liquid": (g.shade(liquid), False),
            "vial_cap": (g.shade(cap, 50), False)}


def solvent(env):
    k = env["size"][1] / 0.12      # profiles are drawn for a 120 mm can; the class is 100 mm

    def sq(pts):
        return [(r, z * k) for r, z in pts]

    body = g.lathe(sq([(0, -0.0600), (0.0330, -0.0600), (0.0347, -0.0585), (0.0347, -0.0540),
                    (0.0350, -0.0525), (0.0350, -0.0495), (0.0347, -0.0480), (0.0347, 0.0480),
                    (0.0350, 0.0495), (0.0350, 0.0525), (0.0347, 0.0540), (0.0347, 0.0560),
                    (0.0325, 0.0572), (0.0120, 0.0572), (0.0120, 0.0555), (0, 0.0555)]),
                   "solvent_body", 72)
    label = g.lathe(sq([(0, -0.0100), (0.0348, -0.0100), (0.0352, -0.0096), (0.0352, 0.0196),
                        (0.0348, 0.0200), (0, 0.0200)]), "solvent_label", 72)
    cap = g.lathe(sq([(0, 0.0555), (0.0108, 0.0555), (0.0115, 0.0562), (0.0115, 0.0590),
                      (0.0110, 0.0600), (0, 0.0600)]), "solvent_cap", 72,
                  radial=lambda t: 1.0 + 0.012 * math.cos(20 * t))
    return {"solvent_body": (g.shade(body), False), "solvent_label": (g.shade(label), False),
            "solvent_cap": (g.shade(cap, 50), False)}


def apple(env):
    R = env["size"][0]
    phi0, depth = 0.45, 0.011
    raw = []
    n = 30
    for i in range(n + 1):
        phi = math.pi - (math.pi - phi0) * i / n          # bottom (pi) to the shoulder (phi0)
        raw.append((math.sin(phi) * (1.0 + 0.05 * math.cos(phi)), math.cos(phi)))
    rmax = max(r for r, _ in raw)
    prof = [(R * r / rmax, R * z) for r, z in raw]
    prof[0] = (0.0, -R)
    rs, zs = prof[-1]
    for i in range(1, 9):                                  # the stem dimple
        a = 1.0 - i / 8
        prof.append((rs * a, zs - depth * (1 - a * a)))
    prof[-1] = (0.0, prof[-1][1])
    ob = g.lathe(prof, "apple", 48,
                 radial=lambda t: 1.0 - 0.018 * (0.5 + 0.5 * math.sin(3 * t + 0.7)))
    g.sphere_uv(ob)
    stem = g.lathe([(0, prof[-1][1] - 0.002), (0.0016, prof[-1][1] - 0.002), (0.0014, R - 0.001),
                    (0.0011, R), (0, R)], "apple_stem", 12)
    return {"apple": (g.shade(ob, 60), True), "apple_stem": (g.shade(stem), False)}


BUILDERS = {"oil-bottle": oil_bottle, "vial": vial, "solvent": solvent, "apple": apple}
