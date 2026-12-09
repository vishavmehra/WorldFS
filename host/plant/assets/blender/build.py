"""Blender entry point: model every asset named in a spec file and export one OBJ per part.

    blender --background --factory-startup --python build.py -- spec.json out_dir [only ...]

The spec is written by host/plant/assets/make_assets.py from scene.py and the scene YAML, so the
sizes here are the plant's own. Every class is checked against its collision envelope and the
script exits non-zero if a part pokes out by more than TOL. OBJ is exported with z up, metres.
"""
import json
import os
import sys
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import containers  # noqa: E402
import fixtures  # noqa: E402
import geo as g  # noqa: E402
import parts  # noqa: E402

TOL = 0.001          # a class part may differ from its collision envelope by this much, m
MAX_TRIS = 5000      # datasets.md 1: keep every mesh small enough for the plant to stay real time
BUILDERS = {**parts.BUILDERS, **containers.BUILDERS}


def tris(ob):
    return sum(len(p.vertices) - 2 for p in ob.data.polygons)


def report(name, ob):
    lo, hi = g.bounds([ob])
    print(f"PART {name} tris={tris(ob)} lo={[round(x, 4) for x in lo]} "
          f"hi={[round(x, 4) for x in hi]}")
    assert tris(ob) <= MAX_TRIS, f"{name}: {tris(ob)} triangles"


def main():
    spec_path, out, *only = g.script_args()
    spec, out = json.load(open(spec_path)), Path(out)
    out.mkdir(parents=True, exist_ok=True)
    failed = []
    for cls, env in spec["classes"].items():
        if only and cls not in only:
            continue
        g.reset()
        built = BUILDERS[cls](env)
        objs = [ob for ob, _ in built.values()]
        lo, hi = g.bounds(objs)
        for ax in range(3):
            for have, want, side in ((lo[ax], env["lo"][ax], "lo"), (hi[ax], env["hi"][ax], "hi")):
                if abs(have - want) > TOL:
                    failed.append(f"{cls}: {side}[{ax}] is {have:.4f}, collision says {want:.4f}")
        for name, (ob, uv) in built.items():
            report(name, ob)
            g.export(ob, out / f"{name}.obj", uv=uv)
    for fx in spec["fixtures"]:
        if only and fx["family"] not in only:
            continue
        g.reset()
        built = fixtures.FAMILIES[fx["family"]](fx["dx"], fx["dy"], fx["h"])
        for suffix, (ob, uv) in built.items():
            report(fx["stem"] + suffix, ob)
            g.export(ob, out / f"{fx['stem']}{suffix}.obj", uv=uv)
    if failed:
        print("ENVELOPE", *failed, sep="\n  ")
        sys.exit(2)
    print("BUILD OK")


main()
