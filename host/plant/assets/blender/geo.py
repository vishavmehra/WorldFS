"""Geometry helpers for the procedural assets. Runs inside Blender (bpy), headless.

Everything is built with bmesh from numbers, so the same script always gives the same mesh. Units
are metres, +z up, and every part is modelled in its own object frame (the class's bounding box
centre), exactly as the plant's collision primitives are. No text, no logos, no brand shapes.
"""
import math
import sys

import bmesh
import bpy
from mathutils import Euler, Matrix, Vector

SHARP_DEG = 38.0   # edges sharper than this stay crisp; everything else is shaded smooth


def script_args():
    return sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def to_object(name, bm):
    bm.normal_update()
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(ob)
    return ob


def sweep(thetas, profiles, name):
    """A closed surface from a profile loop swept around the z axis (torus topology).
    profiles[k] is the loop of (r, z) points at angle thetas[k]; all loops have the same length
    and run counter-clockwise in the (r, z) half plane."""
    bm = bmesh.new()
    n, m = len(thetas), len(profiles[0])
    rings = []
    for th, prof in zip(thetas, profiles):
        c, s = math.cos(th), math.sin(th)
        rings.append([bm.verts.new((r * c, r * s, z)) for r, z in prof])
    for k in range(n):
        a, b = rings[k], rings[(k + 1) % n]
        for j in range(m):
            bm.faces.new((a[j], b[j], b[(j + 1) % m], a[(j + 1) % m]))
    return finish_bm(bm, name)


def lathe(profile, name, segments=64, phase=0.0, radial=None):
    """A solid of revolution. profile is a list of (r, z) from the bottom pole to the top pole
    (r == 0 at both ends makes a closed solid). radial(theta) -> factor scales r (flutes)."""
    thetas = [phase + 2 * math.pi * i / segments for i in range(segments)]
    bm = bmesh.new()
    cols = []
    for th in thetas:
        f = radial(th) if radial else 1.0
        c, s = math.cos(th), math.sin(th)
        cols.append([(r * f * c, r * f * s, z) for r, z in profile])
    pole = {}
    for j, (r, z) in enumerate(profile):
        if r == 0:
            pole[j] = bm.verts.new((0, 0, z))
    rings = []
    for col in cols:
        rings.append([pole[j] if j in pole else bm.verts.new(p) for j, p in enumerate(col)])
    for k in range(segments):
        a, b = rings[k], rings[(k + 1) % segments]
        for j in range(len(profile) - 1):
            quad = (a[j], b[j], b[j + 1], a[j + 1])
            uniq = list(dict.fromkeys(quad))
            if len(uniq) >= 3:
                bm.faces.new(uniq)
    return finish_bm(bm, name)


def prism(poly, z0, z1, name, axis="z"):
    """A convex-or-not simple polygon [(a, b), ...] (counter-clockwise) extruded between z0 and
    z1. axis "z": polygon in x,y; "y": polygon in x,z extruded along y; "x": in y,z along x."""
    bm = bmesh.new()

    def pt(p, d):
        a, b = p
        return {"z": (a, b, d), "y": (a, d, b), "x": (d, a, b)}[axis]

    lo = [bm.verts.new(pt(p, z0)) for p in poly]
    hi = [bm.verts.new(pt(p, z1)) for p in poly]
    bm.faces.new(lo[::-1])
    bm.faces.new(hi)
    for i in range(len(poly)):
        j = (i + 1) % len(poly)
        bm.faces.new((lo[i], lo[j], hi[j], hi[i]))
    return finish_bm(bm, name)


def box(size, name, center=(0, 0, 0), bevel=0.0, segments=2):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co = (v.co.x * size[0] + center[0], v.co.y * size[1] + center[1],
                v.co.z * size[2] + center[2])
    if bevel > 0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=segments,
                        affect="EDGES", profile=0.5)
    return finish_bm(bm, name)


def cyl(r, z0, z1, name, segments=48, center=(0, 0)):
    ob = lathe([(0, z0), (r, z0), (r, z1), (0, z1)], name, segments)
    ob.data.transform(Matrix.Translation((center[0], center[1], 0)))
    return ob


def finish_bm(bm, name):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    return to_object(name, bm)


def transform(ob, loc=(0, 0, 0), rot=(0, 0, 0)):
    """Bake a translation and an XYZ euler rotation (radians) into the mesh."""
    m = Matrix.Translation(loc) @ Euler(rot, "XYZ").to_matrix().to_4x4()
    ob.data.transform(m)
    ob.location = (0, 0, 0)
    ob.rotation_euler = (0, 0, 0)
    return ob


def cut(ob, cutters):
    """Boolean difference, exact solver, then the cutters are deleted."""
    bpy.context.view_layer.objects.active = ob
    for c in cutters:
        # cutters are positioned through ob.location/rotation; bake it first
        c.data.transform(c.matrix_world)
        c.location = (0, 0, 0)
        c.rotation_euler = (0, 0, 0)
        mod = ob.modifiers.new("cut", "BOOLEAN")
        mod.operation = "DIFFERENCE"
        mod.solver = "EXACT"
        mod.object = c
        bpy.ops.object.modifier_apply(modifier=mod.name)
        bpy.data.objects.remove(c, do_unlink=True)
    return ob


def union(ob, others):
    bpy.context.view_layer.objects.active = ob
    for c in others:
        c.data.transform(c.matrix_world)
        mod = ob.modifiers.new("add", "BOOLEAN")
        mod.operation = "UNION"
        mod.solver = "EXACT"
        mod.object = c
        bpy.ops.object.modifier_apply(modifier=mod.name)
        bpy.data.objects.remove(c, do_unlink=True)
    return ob


def hole(r, z0, z1, at=(0, 0), axis="z", segments=24):
    """A cylinder cutter. axis picks the direction it runs along, at is the position across it."""
    c = cyl(r, z0, z1, "cutter", segments)
    if axis == "x":
        transform(c, rot=(0, math.pi / 2, 0))
        c.data.transform(Matrix.Translation((0, at[0], at[1])))
    elif axis == "y":
        transform(c, rot=(-math.pi / 2, 0, 0))
        c.data.transform(Matrix.Translation((at[0], 0, at[1])))
    else:
        c.data.transform(Matrix.Translation((at[0], at[1], 0)))
    return c


def bevel_all(ob, offset, segments=2):
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bmesh.ops.bevel(bm, geom=list(bm.edges), offset=offset, segments=segments, affect="EDGES")
    bm.to_mesh(ob.data)
    bm.free()
    return ob


def shade(ob, sharp_deg=SHARP_DEG):
    """Smooth faces, with edges over sharp_deg left crisp so machined edges keep their light."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    for f in bm.faces:
        f.smooth = True
    for e in bm.edges:
        e.smooth = not (len(e.link_faces) != 2 or e.calc_face_angle(0.0) > math.radians(sharp_deg))
    bm.to_mesh(ob.data)
    bm.free()
    return ob


def box_uv(ob, scale):
    """Triplanar UVs by dominant normal axis; scale is texture repeats per metre."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    uv = bm.loops.layers.uv.new("uv")
    for f in bm.faces:
        ax = max(range(3), key=lambda i: abs(f.normal[i]))
        for lp in f.loops:
            c = lp.vert.co
            a, b = ((c.y, c.z), (c.x, c.z), (c.x, c.y))[ax]
            lp[uv].uv = (a * scale, b * scale)
    bm.to_mesh(ob.data)
    bm.free()


def sphere_uv(ob):
    """Longitude/latitude UVs about the z axis; u wraps once, v runs 0 at the bottom to 1 at
    the top. Pole corners take the mean u of their face."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    zs = [v.co.z for v in bm.verts]
    lo, hi = min(zs), max(zs)
    uv = bm.loops.layers.uv.new("uv")
    for f in bm.faces:
        us = []
        for lp in f.loops:
            c = lp.vert.co
            us.append(None if math.hypot(c.x, c.y) < 1e-7 else
                      math.atan2(c.y, c.x) / (2 * math.pi) + 0.5)
        ref = next(u for u in us if u is not None)
        fixed = [None if u is None else u - round(u - ref) for u in us]
        mean = sum(u for u in fixed if u is not None) / sum(u is not None for u in fixed)
        for lp, u in zip(f.loops, fixed):
            lp[uv].uv = (mean if u is None else u, (lp.vert.co.z - lo) / (hi - lo))
    bm.to_mesh(ob.data)
    bm.free()


def join(objs, name):
    for o in bpy.data.objects:
        o.select_set(False)
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.join()
    objs[0].name = name
    return objs[0]


def bounds(objs):
    lo = Vector((1e9, 1e9, 1e9))
    hi = Vector((-1e9, -1e9, -1e9))
    for ob in objs:
        for v in ob.data.vertices:
            p = ob.matrix_world @ v.co
            lo = Vector(min(a, b) for a, b in zip(lo, p))
            hi = Vector(max(a, b) for a, b in zip(hi, p))
    return lo, hi


def export(ob, path, uv=False):
    for o in bpy.data.objects:
        o.select_set(False)
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.wm.obj_export(filepath=str(path), export_selected_objects=True, forward_axis="Y",
                          up_axis="Z", export_uv=uv, export_normals=True,
                          export_materials=False, export_triangulated_mesh=True,
                          apply_modifiers=True)
