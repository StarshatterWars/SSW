"""Build the visible Zodiac pressure shell and glazing from the hard-roof master."""
import json
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector

arguments = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
output = Path(arguments[0]) if arguments else Path(__file__).resolve().parent
output.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(Path.home() / ".codex/skills/blender-modeler/scripts"))
import modelkit

host = bpy.data.objects["Zodiac hull with rear aperture"]
# Width limits, fore/aft limits and height limits in the master hull's local metres.
window_bands = (
    (.018, .218, -2.27, -1.72, .290, .465),
    (.24, 1., -2.05, -1.47, .205, .354),
    (.34, 1., -.04, .49, .270, .442),
    (.34, 1., .83, 1.36, .270, .442),
)
glass = modelkit.material("ZodiacPressureGlass", (.13, .29, .41), .22, .06)
liner_material = modelkit.material("ZodiacPressureLiner", (.18, .24, .30), .46, .31)
frame_material = modelkit.material("ZodiacWindowFrame", (.30, .37, .43), .35, .56)
beacon_material = modelkit.material("ZodiacAntennaLight", (.18, .48, .60), .34, .10)
beacon_shader = beacon_material.node_tree.nodes.get("Principled BSDF")
beacon_shader.inputs["Emission Color"].default_value = (.26, .69, .90, 1.)
beacon_shader.inputs["Emission Strength"].default_value = 1.4
shell = host.copy()
shell.data = host.data.copy()
bpy.context.scene.collection.objects.link(shell)
shell.name = "SM_ZodiacBoardingHull"
shell.hide_set(False)
shell.hide_render = False
shell.data.materials.append(glass)
glass_slot = len(shell.data.materials) - 1

mesh = bmesh.new()
mesh.from_mesh(shell.data)
antennae = []
visited = set()
for candidate in mesh.verts:
    if candidate in visited or candidate.co.y >= -3.23:
        continue
    island = {candidate}
    frontier = [candidate]
    while frontier:
        current = frontier.pop()
        for edge in current.link_edges:
            other = edge.other_vert(current)
            if other not in island:
                island.add(other)
                frontier.append(other)
    visited.update(island)
    if len(island) != 4 or max(vertex.co.y for vertex in island) >= -3.03:
        continue
    ordered = sorted((vertex.co.copy() for vertex in island), key=lambda point: point.y)
    tip = (ordered[0] + ordered[1]) * .5
    base = (ordered[2] + ordered[3]) * .5
    antennae.append((base, tip))
assert len(antennae) == 3
bmesh.ops.delete(mesh, geom=list(visited), context="VERTS")
planes = ({-.60, .60}, {-2.30, 2.27}, {.11})
for near, far, front, rear, bottom, top in window_bands:
    planes[0].update((-far, -near, near, far))
    planes[1].update((front, rear))
    planes[2].update((bottom, top))
for axis, coordinates in enumerate(planes):
    normal = Vector(tuple(float(i == axis) for i in range(3)))
    for coordinate in sorted(coordinates):
        bmesh.ops.bisect_plane(mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces],
                              dist=1.e-6, plane_co=normal * coordinate, plane_no=normal)
bmesh.ops.dissolve_degenerate(mesh, edges=list(mesh.edges), dist=1.e-6)
bmesh.ops.triangulate(mesh, faces=list(mesh.faces))

window_area = [[0., 0.] for _ in window_bands]
liner_vertices = []
liner_faces = []
liner_indices = {}
for face in mesh.faces:
    center = face.calc_center_median()
    for index, (near, far, front, rear, bottom, top) in enumerate(window_bands):
        if near < abs(center.x) < far and front < center.y < rear and bottom < center.z < top:
            face.material_index = glass_slot
            window_area[index][int(center.x > 0.)] += face.calc_area()
            break
    else:
        if abs(center.x) < .60 and -2.30 < center.y < 2.27 and center.z > .11:
            inverted = []
            for vertex in reversed(tuple(face.verts)):
                if vertex not in liner_indices:
                    x, y, z = vertex.co
                    liner_indices[vertex] = len(liner_vertices)
                    liner_vertices.append((x * .978, y, z - .010))
                inverted.append(liner_indices[vertex])
            liner_faces.append(inverted)

assert all(min(port, starboard) > .025 and abs(port-starboard) < .008
           for port, starboard in window_area), window_area
assert len(liner_faces) > 100
from mathutils.bvhtree import BVHTree
host_tree = BVHTree.FromPolygons([vertex.co.copy() for vertex in host.data.vertices],
                                 [face.vertices[:] for face in host.data.polygons])
# Close the sloped space between the pressed canopy and the lower wall sills.
wall_stations = [
    (-2.19, .215, .196), (-2.03, .226, .196), (-1.50, .226, .196),
    (-1.10, .226, .196), (-.88, .392, .234), (-.53, .392, .260),
    (-.10, .392, .263), (.70, .392, .263), (1.40, .392, .263),
    (1.83, .392, .263), (2.17, .255, .240), (2.27, .255, .225),
]
for side in (-1, 1):
    index = len(liner_vertices)
    for y, sill, height in wall_stations:
        hit = host_tree.ray_cast(Vector((0, y, height)), Vector((side, 0, 0)))[0]
        assert hit is not None, (side, y, height)
        liner_vertices.extend(((side*sill, y, .095), (hit.x*.982, y, height)))
    for i in range(len(wall_stations)-1):
        face = tuple(index + i*2 + j for j in (0, 2, 3, 1))
        liner_faces.append(face if side < 0 else tuple(reversed(face)))
rim_points = [
    [vertex.co.copy() for vertex in edge.verts]
    for edge in mesh.edges
    if len(edge.link_faces) == 2 and
    sum(face.material_index == glass_slot for face in edge.link_faces) == 1
]
uv = mesh.loops.layers.uv.active
if uv:
    for face in mesh.faces:
        a, b, c = [loop[uv].uv.copy() for loop in face.loops]
        if abs((b-a).cross(c-a)) < 1.e-9:
            face.loops[1][uv].uv = a + Vector((.0005, 0))
            face.loops[2][uv].uv = a + Vector((0, .0005))
mesh.to_mesh(shell.data)
mesh.free()

liner_mesh = bpy.data.meshes.new("Zodiac inward-facing pressure shell")
liner_mesh.from_pydata(liner_vertices, [], liner_faces)
assert not liner_mesh.validate()
liner_mesh.update()
liner = bpy.data.objects.new("SM_ZodiacPressureLiner", liner_mesh)
bpy.context.scene.collection.objects.link(liner)
liner_mesh.materials.append(liner_material)
# Solid material continues below the stamped canopy and overlaps the existing floor.
for side in (-1, 1):
    for start, end, width in ((-2.04, -.98, .226), (-.98, 1.91, .392), (1.91, 2.27, .255)):
        sill = modelkit.box("Pressure hull lower sill", (.028, end-start+.012, .255),
                            (side * width, (start+end)/2, -.017))
        modelkit.finish(sill, bevel=.006, segments=2)
        sill.data.materials.append(liner_material)
        sill.select_set(False)
        sill["pressure_liner"] = True

for start, end in rim_points:
    a = Vector((start.x * .989, start.y, start.z - .005))
    b = Vector((end.x * .989, end.y, end.z - .005))
    if (b-a).length < .001:
        continue
    frame = modelkit.cylinder("Glazing frame", .011, (b-a).length + .010, (a+b)/2, segments=8)
    frame.rotation_euler = (b-a).to_track_quat("Z", "Y").to_euler()
    frame.data.materials.append(frame_material)
    frame["pressure_liner"] = True

def select(parts):
    bpy.ops.object.select_all(action="DESELECT")
    for part in parts:
        part.hide_set(False)
        part.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]


antenna_parts = []
metal = next(material for material in shell.data.materials if material.name == "TerellianRoofArmor")
for base, tip in sorted(antennae, key=lambda antenna: antenna[0].x):
    axis = (tip - base).normalized()
    for label, start, end, radius, material in (
        ("Antenna mounting collar", base - axis*.015, base + axis*.062, .016, metal),
        ("Antenna shaft", base, tip - axis*.015, .0085, metal),
        ("Antenna tip light", tip - axis*.025, tip + axis*.004, .010, beacon_material),
    ):
        part = modelkit.cylinder(label, radius, (end-start).length, (start+end)/2, segments=16)
        part.rotation_euler = axis.to_track_quat("Z", "Y").to_euler()
        part.data.materials.append(material)
        antenna_parts.append(part)
select([shell] + antenna_parts)
bpy.ops.object.join()
shell = bpy.context.object


select([liner] + [part for part in bpy.context.scene.objects if part.get("pressure_liner")])
bpy.ops.object.convert(target="MESH")
bpy.ops.object.join()
liner = bpy.context.object
bpy.ops.object.mode_set(mode="EDIT")
bpy.ops.mesh.select_all(action="SELECT")
bpy.ops.uv.smart_project(island_margin=.003)
bpy.ops.object.mode_set(mode="OBJECT")
liner.data.transform(liner.matrix_world)
liner.matrix_world = Matrix.Identity(4)
assert not liner.data.validate()

for part in (shell, liner):
    select([part])
    bpy.ops.export_scene.fbx(filepath=str(output / (part.name + ".fbx")),
                             use_selection=True, add_leaf_bones=False,
                             bake_anim=False, mesh_smooth_type="FACE")

model_report = {
    "window_area_by_pair_square_metres": window_area,
    "liner_faces": len(liner.data.polygons),
    "glazing_edge_segments": len(rim_points),
    "cylindrical_antennae": len(antennae),
}
(output / "ZodiacWindowFit.json").write_text(json.dumps(model_report, indent=2), encoding="utf-8")
bpy.context.preferences.filepaths.save_version = 0
bpy.ops.wm.save_as_mainfile(filepath=str(output / "Zodiac-Terellian-Windowed.blend"))
