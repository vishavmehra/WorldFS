"""The small parts: gear, bracket, sensor box, motor, ball bearing. Runs inside Blender.

Each builder returns {part_name: (object, uses_uv)}. A part is one material. Every part is built
inside the envelope of the plant's collision primitive for its class (env["lo"], env["hi"]), so
depth seen by a camera matches what the physics sees.
"""
import math

import geo as g


def gear(env):
    R, H = env["size"][0], env["size"][1] / 2
    teeth, root = 20, env["size"][0] - 0.0045
    bore, hub, web, ch, rec = 0.006, 0.0115, 0.0200, 0.0006, 0.0018

    def profile(rk):
        top = [(bore + 0.0006, H), (hub, H), (hub + 0.0012, H - rec), (web, H - rec),
               (web + 0.0012, H), (rk - ch, H), (rk, H - ch)]
        bot = [(rk, -H + ch), (rk - ch, -H), (web + 0.0012, -H), (web, -H + rec),
               (hub + 0.0012, -H + rec), (hub, -H), (bore + 0.0006, -H)]
        return top + bot + [(bore, -H + 0.0006), (bore, H - 0.0006)]

    thetas, profiles = [], []
    for i in range(teeth):
        base = 2 * math.pi * i / teeth
        for off, rk in ((-6.5, root), (-2.2, R), (2.2, R), (6.5, root)):
            thetas.append(base + math.radians(off))
            profiles.append(profile(rk))
    ob = g.sweep(thetas, profiles, "gear")
    g.cut(ob, [g.box((0.0035, 0.002, 2 * H + 0.004), "key", center=(bore + 0.0002, 0, 0))])
    return {"gear": (g.shade(ob), False)}


def bracket(env):
    """A U channel: the planner grips every object across its bounding box, and a pinch across
    a channel meets a wall on each side (an angle bracket would offer only one)."""
    w, d, ht, t = 0.04, 0.06, 0.05, 0.01
    poly = [(-w / 2, -ht / 2), (w / 2, -ht / 2), (w / 2, ht / 2), (w / 2 - t, ht / 2),
            (w / 2 - t, -ht / 2 + t), (-w / 2 + t, -ht / 2 + t), (-w / 2 + t, ht / 2),
            (-w / 2, ht / 2)]
    ob = g.prism(poly, -d / 2, d / 2, "bracket", axis="y")
    g.bevel_all(ob, 0.0008)
    holes = [g.hole(0.0035, -0.03, -0.01, at=(0.0, y)) for y in (-0.018, 0.018)]
    holes += [g.hole(0.0035, -0.03, 0.03, at=(y, 0.008), axis="x") for y in (-0.018, 0.018)]
    g.cut(ob, holes)
    return {"bracket": (g.shade(ob), False)}


def sensor(env):
    base = g.box((0.05, 0.07, 0.024), "sensor_base", center=(0, 0, -0.008), bevel=0.0018,
                 segments=3)
    lid = g.box((0.05, 0.07, 0.016), "sensor_lid", center=(0, 0, 0.012), bevel=0.0018,
                segments=3)
    g.cut(base, [g.hole(0.0045, -0.03, -0.0205, at=(0, -0.008), axis="x"),
                 g.hole(0.0035, 0.0235, 0.03, at=(0, -0.008), axis="x")])
    g.union(base, [_pin(-0.0235, -0.0200)])
    g.cut(lid, [g.cyl(0.002, 0.0188, 0.0205, "screw", 16, (sx * 0.0205, sy * 0.0305))
                for sx in (-1, 1) for sy in (-1, 1)])
    return {"sensor_base": (g.shade(base), False), "sensor_lid": (g.shade(lid), False)}


def _pin(x0, x1):
    c = g.cyl(0.0015, x0, x1, "pin", 12)
    g.transform(c, rot=(0, math.pi / 2, 0))
    c.data.transform(g.Matrix.Translation((0, 0, -0.008)))
    return c


def motor(env):
    body = g.box((0.06, 0.08, 0.08), "motor_body", center=(-0.02, 0, 0), bevel=0.007,
                 segments=4)
    fins = [g.box((0.052, 0.004, 0.0025), "fin", center=(-0.02, sy * 0.0405, z))
            for sy in (-1, 1) for z in (-0.026, -0.013, 0.0, 0.013, 0.026)]
    cap = [g.hole(0.024, -0.06, -0.0482, at=(0, 0), axis="x")]
    cap += [g.hole(0.0025, -0.06, -0.0472, at=(sy * 0.031, sz * 0.031), axis="x", segments=12)
            for sy in (-1, 1) for sz in (-1, 1)]
    g.cut(body, fins + cap)

    prof = [(0, 0.010), (0.0385, 0.010), (0.0400, 0.0115), (0.0400, 0.0445), (0.0385, 0.0460),
            (0.0235, 0.0460), (0.0235, 0.0470), (0.0225, 0.0475), (0.0, 0.0475)]
    flange = g.lathe(prof, "motor_flange", 64)
    g.cut(flange, [g.hole(0.0025, 0.0435, 0.05, at=(sx * 0.0212, sy * 0.0212), segments=12)
                   for sx in (-1, 1) for sy in (-1, 1)])
    g.transform(flange, rot=(0, math.pi / 2, 0))
    shaft = g.lathe([(0, 0.0465), (0.0050, 0.0465), (0.0050, 0.0495), (0.0045, 0.0500),
                     (0, 0.0500)], "motor_shaft", 24)
    g.transform(shaft, rot=(0, math.pi / 2, 0))
    return {"motor_body": (g.shade(body), False), "motor_flange": (g.shade(flange), False),
            "motor_shaft": (g.shade(shaft), False)}


def bearing(env):
    R, dg, w = env["size"][0], 0.0008, 0.10
    prof = []
    n = 36
    for i in range(n + 1):
        phi = math.pi * i / n
        rr = R - dg * math.exp(-(((phi - math.pi / 2) / w) ** 2))
        prof.append((0.0 if i in (0, n) else rr * math.sin(phi), -rr * math.cos(phi)))
    ob = g.lathe(prof, "ball", 48)
    balls = []
    for k in range(12):
        a = 2 * math.pi * k / 12
        b = g.lathe([(0, -0.0011), (0.0008, -0.0008), (0.0011, 0), (0.0008, 0.0008),
                     (0, 0.0011)], "b", 12)
        b.data.transform(g.Matrix.Translation(((R - 0.0012) * math.cos(a),
                                               (R - 0.0012) * math.sin(a), 0)))
        balls.append(b)
    g.union(ob, balls)
    return {"bearing": (g.shade(ob, 50), False)}


BUILDERS = {"gear": gear, "bracket": bracket, "sensor-box": sensor, "motor": motor,
            "ball-bearing": bearing}
