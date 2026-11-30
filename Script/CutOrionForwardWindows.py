"""Cut Orion's two painted forward window rows in the 2.23 km hull."""
import json
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "Saved/Phase6/OrionLaunchBayComponents/OrionHullWithoutLaunchInterior.fbx"
OUTPUT = ROOT / "ArtSource/Assets/Orion/Windows"
# In the launch-review coordinate system, measured from the emissive atlas.
ROWS = ((468.38, 6.975, 19.6, 25.45), (468.00, 6.9875, 29.55, 35.45))
COUNT = 22
WIDTH = 5.90
INNER_SIDE = 195.0
EPSILON = .035


def exterior_y(z):
    return 214.73 - .405 * z


def bisect(mesh, axis, value):
    normal = Vector(tuple(float(index == axis) for index in range(3)))
    selected = set()
    for face in mesh.faces:
        points = [v.co for v in face.verts]
        low = min(p[axis] for p in points)
        high = max(p[axis] for p in points)
        if not low < value < high:
            continue
        if max(abs(p.y) for p in points) < 196 or min(p.z for p in points) > 36 or max(p.z for p in points) < 19:
            continue
        if min(p.x for p in points) > 619 or max(p.x for p in points) < 464:
            continue
        selected.add(face)
        selected.update(face.edges)
        selected.update(face.verts)
    if selected:
        bmesh.ops.bisect_plane(mesh, geom=list(selected), dist=1e-5,
                               plane_co=normal * value, plane_no=normal)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(SOURCE))
    hull, = [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]
    hull.data.transform(hull.matrix_world)
    hull.matrix_world = Matrix.Identity(4)
    hull.name = "OrionHullForwardWindows"
    hull.data.materials.append(bpy.data.materials.new("WindowReveal"))
    reveal_slot = len(hull.data.materials) - 1
    mesh = bmesh.new()
    mesh.from_mesh(hull.data)
    for first, pitch, low, high in ROWS:
        for elevation in (low, high):
            bisect(mesh, 2, elevation)
        for index in range(COUNT):
            middle = first + pitch * index
            bisect(mesh, 0, middle - WIDTH / 2)
            bisect(mesh, 0, middle + WIDTH / 2)

    removed = []
    windows = []
    for side in (-1, 1):
        for row, (first, pitch, low, high) in enumerate(ROWS):
            for index in range(COUNT):
                x = first + pitch * index
                left, right = x - WIDTH / 2, x + WIDTH / 2
                def matches(face):
                    p = face.calc_center_median()
                    return (left < p.x < right and low < p.z < high and
                            abs(side * p.y - exterior_y(p.z)) < EPSILON)
                aperture = {f for f in mesh.faces if matches(f)}
                assert aperture, (side, row, index, x)
                edges = {edge for face in aperture for edge in face.edges
                         if any(neighbor not in aperture for neighbor in edge.link_faces)}
                degrees = {}
                for edge in edges:
                    for vertex in edge.verts:
                        degrees[vertex] = degrees.get(vertex, 0) + 1
                assert degrees and all(degree == 2 for degree in degrees.values()), (side, row, index, degrees)
                inner = {v: mesh.verts.new((v.co.x, side * INNER_SIDE, v.co.z)) for v in degrees}
                for edge in edges:
                    a, b = edge.verts
                    cut_face = next(face for face in edge.link_faces if face in aperture)
                    cut_loop = next(loop for loop in cut_face.loops if loop.edge == edge)
                    if cut_loop.vert != a:
                        a, b = b, a
                    sleeve = mesh.faces.new((a, b, inner[b], inner[a]))
                    sleeve.material_index = reveal_slot
                removed.extend(aperture)
                windows.append({"side": side, "row": row, "x": x, "low": low, "high": high,
                                "width": WIDTH, "interiorY": side * INNER_SIDE})

    bmesh.ops.delete(mesh, geom=removed, context="FACES")
    mesh.normal_update()
    mesh.to_mesh(hull.data)
    mesh.free()
    hull.data.update()
    tree = BVHTree.FromPolygons([v.co for v in hull.data.vertices],
                               [tuple(f.vertices) for f in hull.data.polygons])
    for window in windows:
        side, x = window["side"], window["x"]
        z = (window["low"] + window["high"]) * .5
        hit, *_ = tree.ray_cast(Vector((x, side * 800, z)), Vector((0, -side, 0)))
        assert hit is None or side * hit.y < INNER_SIDE - .1, (window, hit)
        separator = x + ROWS[window["row"]][1] * .5
        skin, *_ = tree.ray_cast(Vector((separator, side * 800, z)), Vector((0, -side, 0)))
        assert skin and abs(side * skin.y - exterior_y(z)) < EPSILON, (window, skin)

    OUTPUT.mkdir(parents=True, exist_ok=True)
    bpy.context.scene.unit_settings.system = "METRIC"
    bpy.context.view_layer.objects.active = hull
    hull.select_set(True)
    bpy.ops.export_scene.fbx(filepath=str(OUTPUT / (hull.name + ".fbx")), use_selection=True,
                             object_types={"MESH"}, add_leaf_bones=False, bake_anim=False,
                             mesh_smooth_type="FACE")
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / (hull.name + ".blend")))
    (OUTPUT / "forward_windows.json").write_text(json.dumps(windows, indent=2) + "\n")
    print(f"ORION_FORWARD_WINDOWS {len(windows)} clear apertures with welded interior reveals")


if __name__ == "__main__":
    main()
