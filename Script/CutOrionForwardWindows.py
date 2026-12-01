"""Cut Orion's two painted forward window rows in the 2.23 km hull."""
import json
from pathlib import Path
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import delaunay_2d_cdt

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from CutOrionBridgeWindows import cut_bridge_windows
from CutOrionAtlasWindows import cut_atlas_windows, export_glazing
from SealOrionRecoveryBacks import seal_recovery_backs
from ReplaceOrionRecoveryAntennas import replace_recovery_antennas
SOURCE = ROOT / "Saved/Phase6/OrionLaunchBayComponents/OrionHullWithoutLaunchInterior.fbx"
OUTPUT = ROOT / "ArtSource/Assets/Orion/Windows"
# In the launch-review coordinate system, measured from the emissive atlas.
ROWS = ((468.38, 6.975, 19.6, 25.45), (468.00, 6.9875, 29.55, 35.45))
COUNT = 22
WIDTH = 5.90
REVEAL_DEPTH = .32
EPSILON = .035


def exterior_y(z):
    return 214.73 - .405 * z


def weld_room_wall(mesh, side, row, frames, material_index):
    low, high = ROWS[row][2:]
    floor = (18.30, 28.25)[row] - .03
    ceiling = high + .63
    coordinates, references, edges = [], [], set()
    index_by_coordinate = {}

    def point(x, z, existing=None):
        key = round(x, 5), round(z, 5)
        if key not in index_by_coordinate:
            index_by_coordinate[key] = len(coordinates)
            coordinates.append(Vector((x, z)))
            references.append(existing)
        elif existing is not None:
            index = index_by_coordinate[key]
            assert references[index] is None or references[index] == existing
            references[index] = existing
        return index_by_coordinate[key]

    def edge(a, b):
        edges.add(tuple(sorted((a, b))))

    boundary = [point(x, z) for x, z in ((463.88, floor), (624.12, floor),
                                          (624.12, ceiling), (463.88, ceiling))]
    for index, vertex in enumerate(boundary):
        edge(vertex, boundary[(index + 1) % len(boundary)])
    frame_edges = []
    for frame in frames:
        for a, b in frame:
            edge(point(a.co.x, a.co.z, a), point(b.co.x, b.co.z, b))
            frame_edges.append((a, b))

    mullions = [ROWS[row][0] + ROWS[row][1] * (index + .5) for index in range(COUNT - 1)]
    returns = []
    for x in range(464, 625, 32):
        anchor = min(mullions, key=lambda pos: abs(pos - x)) if 464 < x < 624 else x
        for face_direction in (-1, 1):
            # Keep end faces inside the liner perimeter and side faces between panes.
            seam = anchor + face_direction * .105
            edge(point(seam, floor), point(seam, ceiling))
            returns.append((seam, x + face_direction * .11, face_direction))

    vertices, _, triangles, original_ids, _, _ = delaunay_2d_cdt(coordinates, list(edges), [], 0, .00003)
    liner = []
    uv_layer = mesh.loops.layers.uv.verify()
    for vertex, ids in zip(vertices, original_ids):
        original = next((references[index] for index in ids if references[index] is not None), None)
        liner.append(original or mesh.verts.new((vertex.x, side * (exterior_y(vertex.y) - REVEAL_DEPTH), vertex.y)))

    def face(points, axis, direction):
        skin = mesh.faces.new(points)
        skin.material_index = material_index
        skin.normal_update()
        if skin.normal[axis] * direction < 0:
            skin.normal_flip()
        for loop in skin.loops:
            vertex = loop.vert.co
            loop[uv_layer].uv = ((vertex.x if axis == 1 else vertex.y) * .5, vertex.z * .5)

    for triangle in triangles:
        x = sum(vertices[index].x for index in triangle) / 3
        z = sum(vertices[index].y for index in triangle) / 3
        if low < z < high and any(abs(x - (ROWS[row][0] + ROWS[row][1] * index)) < WIDTH / 2
                                  for index in range(COUNT)):
            continue
        face([liner[index] for index in triangle], 1, -side)

    for seam, x, face_direction in returns:
        rim = sorted((liner[index] for index, vertex in enumerate(vertices) if abs(vertex.x - seam) < .0002),
                     key=lambda vertex: vertex.co.z)
        assert len(rim) >= 2
        join = [mesh.verts.new((x, side * 194.90, vertex.co.z)) for vertex in rim]
        for index in range(len(rim) - 1):
            face((join[index], rim[index], rim[index + 1], join[index + 1]), 0, face_direction)
        assert all(len(mesh.edges.get((a, b)).link_faces) >= 2 for a, b in zip(rim, rim[1:]))

    assert all(len(mesh.edges.get((a, b)).link_faces) == 2 for a, b in frame_edges)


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
    uv_layer = mesh.loops.layers.uv.verify()
    for first, pitch, low, high in ROWS:
        for elevation in (low, high):
            bisect(mesh, 2, elevation)
        for index in range(COUNT):
            middle = first + pitch * index
            bisect(mesh, 0, middle - WIDTH / 2)
            bisect(mesh, 0, middle + WIDTH / 2)

    removed = []
    windows = []
    weld_edges = []
    for side in (-1, 1):
        for row, (first, pitch, low, high) in enumerate(ROWS):
            frames = []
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
                inner = {v: mesh.verts.new((v.co.x, side * (exterior_y(v.co.z) - REVEAL_DEPTH), v.co.z))
                         for v in degrees}
                frames.append([(inner[edge.verts[0]], inner[edge.verts[1]]) for edge in edges])
                for edge in edges:
                    a, b = edge.verts
                    cut_face = next(face for face in edge.link_faces if face in aperture)
                    cut_loop = next(loop for loop in cut_face.loops if loop.edge == edge)
                    if cut_loop.vert != a:
                        a, b = b, a
                    sleeve = mesh.faces.new((a, b, inner[b], inner[a]))
                    weld_edges.extend(((a, b), (inner[a], inner[b])))
                    sleeve.material_index = reveal_slot
                    axis = 0 if abs(a.co.x - b.co.x) > abs(a.co.z - b.co.z) else 2
                    for loop in sleeve.loops:
                        vertex = loop.vert.co
                        loop[uv_layer].uv = (vertex[axis] * .5, vertex.y * .5)
                removed.extend(aperture)
                windows.append({"side": side, "row": row, "x": x, "low": low, "high": high,
                                "width": WIDTH, "interiorY": side * (exterior_y((low + high) / 2) - REVEAL_DEPTH),
                                "slopeYPerZ": -side * .405})
            weld_room_wall(mesh, side, row, frames, reveal_slot)

    bmesh.ops.delete(mesh, geom=removed, context="FACES")
    for a, b in weld_edges:
        edge = mesh.edges.get((a, b))
        assert edge and edge.is_manifold and edge.is_contiguous, (a.co, b.co)
    bridge_windows = cut_bridge_windows(mesh, reveal_slot, uv_layer)
    mesh.normal_update()
    atlas_panes, deferred = cut_atlas_windows(mesh, reveal_slot, uv_layer,
        ROOT / "ArtSource/Assets/Orion/Windows/atlas_window_candidates.json")
    seal_recovery_backs(mesh, reveal_slot, uv_layer)
    antenna_lights = replace_recovery_antennas(mesh, reveal_slot, uv_layer)
    mesh.normal_update()
    mesh.to_mesh(hull.data)
    mesh.free()
    hull.data.update()
    tree = BVHTree.FromPolygons([v.co for v in hull.data.vertices],
                               [tuple(f.vertices) for f in hull.data.polygons])
    for window in windows:
        side, x = window["side"], window["x"]
        z = (window["low"] + window["high"]) * .5
        for dx in (-.46, 0., .46):
            for dz in (-.46, 0., .46):
                test_x = x + dx * window["width"]
                test_z = z + dz * (window["high"] - window["low"])
                hit, *_ = tree.ray_cast(Vector((test_x, side * 800, test_z)), Vector((0, -side, 0)))
                assert hit is None or side * hit.y < exterior_y(test_z) - REVEAL_DEPTH - .1, (window, hit)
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
    export_glazing(atlas_panes, OUTPUT / "OrionAtlasWindowGlazing.fbx")
    lens = bpy.data.materials.new("Recovery antenna tip lamps")
    lens.diffuse_color = (.8, .94, 1., 1.)
    for index, lamp in enumerate(antenna_lights, 1):
        position = lamp["position_m"]
        bpy.ops.mesh.primitive_uv_sphere_add(segments=16, ring_count=8, radius=lamp["lamp_radius_m"], location=position)
        bulb = bpy.context.object
        bulb.name = f"Recovery antenna lens {index:02}"
        bulb.data.materials.append(lens)
        light = bpy.data.lights.new(f"Recovery antenna point {index:02}", type="POINT")
        light.energy = 140.
        light.shadow_soft_size = .8
        fixture = bpy.data.objects.new(light.name, light)
        bpy.context.collection.objects.link(fixture)
        fixture.location = position
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / (hull.name + ".blend")))
    (OUTPUT / "forward_windows.json").write_text(json.dumps(windows, indent=2) + "\n")
    (OUTPUT / "bridge_windows.json").write_text(json.dumps(bridge_windows, indent=2) + "\n")
    (OUTPUT / "atlas_windows_deferred.json").write_text(json.dumps(deferred, separators=(",", ":")) + "\n")
    (OUTPUT / "recovery_antenna_lights.json").write_text(json.dumps(antenna_lights, indent=2) + "\n")
    print(f"ORION_BRIDGE_WINDOWS {len(bridge_windows)} clear apertures welded on Decks 1 and 2")
    print(f"ORION_FORWARD_WINDOWS {len(windows)} clear apertures with welded interior walls and divider returns")


if __name__ == "__main__":
    main()
