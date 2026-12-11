"""Build the visible Zodiac pressure shell and glazing from the hard-roof master."""
import json
from math import ceil
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import barycentric_transform

arguments = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
output = Path(arguments[0]) if arguments else Path(__file__).resolve().parent
output.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(Path.home() / ".codex/skills/blender-modeler/scripts"))
import modelkit

host = bpy.data.objects["Zodiac hull with rear aperture"]
# Width, fore/aft and height limits in the master hull's local metres.
window_bands = (
    (.014, .265, -2.97, -2.21, .145, .451, .021),
    (.350, .590, .03, .46, .325, .434, .045),
    (.350, .590, .89, 1.32, .325, .434, .045),
)
glass = modelkit.material("ZodiacPressureGlass", (.27, .34, .40), .24, .02)
liner_material = modelkit.material("ZodiacPressureLiner", (.18, .24, .30), .46, .31)
frame_material = modelkit.material("ZodiacWindowFrame", (.12, .17, .21), .48, .34)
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
canopy_slot = next(index for index, material in enumerate(shell.data.materials)
                   if material.name == "TerellianRoofArmor")
original_positions = [vertex.co.copy() for vertex in shell.data.vertices]
canopy_vertices = {vertex for face in shell.data.polygons if face.material_index == canopy_slot
                   for vertex in face.vertices}
neighbors = [set() for _ in shell.data.vertices]
for edge in shell.data.edges:
    a, b = edge.vertices
    neighbors[a].add(b)
    neighbors[b].add(a)
for _ in range(3):
    positions = [vertex.co.copy() for vertex in shell.data.vertices]
    for vertex in shell.data.vertices:
        i = vertex.index
        x, y, z = original_positions[i]
        if i in canopy_vertices or not neighbors[i] or not (-3.18 < y < -1.55 and abs(x) < .555 and z > .075):
            continue
        weight = min(1., (y+3.18)/.16, (-1.55-y)/.16, (.555-abs(x))/.11, (z-.075)/.07)
        average = sum((positions[j] for j in neighbors[i]), Vector()) / len(neighbors[i])
        displacement = positions[i].lerp(average, .57*weight) - original_positions[i]
        if displacement.length > .018:
            displacement.length = .018
        vertex.co = original_positions[i] + displacement
nose_smoothing = max((vertex.co - original_positions[vertex.index]).length for vertex in shell.data.vertices)
reference_positions = [vertex.co.copy() for vertex in shell.data.vertices]
host_tree = BVHTree.FromPolygons(reference_positions, [face.vertices[:] for face in host.data.polygons])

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
def slice_plane(normal, coordinate):
    bmesh.ops.bisect_plane(mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces],
                          dist=1.e-6, plane_co=normal * (coordinate / normal.length_squared),
                          plane_no=normal)


window_corner_planes = []
planes = ({-.60, .60}, {-2.30, 2.27}, {.11})
for index, (near, far, front, rear, bottom, top, corner) in enumerate(window_bands):
    planes[0].update((-far, -near, near, far))
    planes[1].update((front, rear))
    planes[2].update((bottom, top))
    low, high = (near, far) if index == 0 else (bottom, top)
    corner_planes = []
    for side in (-1., 1.) if index == 0 else (1.,):
        for y_sign, y_limit in ((-1., front), (1., rear)):
            for other_sign, other_limit in ((-1., low), (1., high)):
                normal = Vector((side * other_sign, y_sign, 0.)) if index == 0 else Vector((0., y_sign, other_sign))
                limit = y_sign*y_limit + other_sign*other_limit - corner
                slice_plane(normal, limit)
                corner_planes.append((side if index == 0 else 0., normal, limit))
    window_corner_planes.append(corner_planes)
for axis, coordinates in enumerate(planes):
    normal = Vector(tuple(float(i == axis) for i in range(3)))
    for coordinate in sorted(coordinates):
        slice_plane(normal, coordinate)
bmesh.ops.dissolve_degenerate(mesh, edges=list(mesh.edges), dist=1.e-6)
bmesh.ops.triangulate(mesh, faces=list(mesh.faces))

window_area = [[0., 0.] for _ in window_bands]
liner_vertices = []
liner_faces = []
liner_indices = {}
window_candidates = {}


def smoothstep(t):
    t = max(0., min(1., t))
    return t * t * (3 - 2 * t)


def fair_cockpit_side(x, y, z):
    # Bridge the backs of the exterior cheek recesses with the cabin skin.
    length_blend = smoothstep((y + 2.22) / .24) * smoothstep((-1.17 - y) / .34)
    height_blend = smoothstep((.35 - z) / .095)
    return min(abs(x), abs(x) + (.308 - abs(x)) * length_blend * height_blend)


for face in mesh.faces:
    center = face.calc_center_median()
    for index, (near, far, front, rear, bottom, top, _) in enumerate(window_bands):
        if index == 0 and face.material_index != canopy_slot:
            continue
        if (near < abs(center.x) < far and front < center.y < rear and bottom < center.z < top
            and all(normal.dot(center) <= limit + 1.e-6 for side, normal, limit in window_corner_planes[index]
                    if side == 0. or side*center.x > 0.)):
            side = int(center.x > 0.)
            window_candidates.setdefault((index, side), set()).add(face)
            break

window_patches = {}
for (index, side), candidates in window_candidates.items():
    patches = []
    while candidates:
        island = {candidates.pop()}
        frontier = list(island)
        while frontier:
            face = frontier.pop()
            for edge in face.edges:
                for neighbor in edge.link_faces:
                    if neighbor in candidates:
                        candidates.remove(neighbor)
                        island.add(neighbor)
                        frontier.append(neighbor)
        patches.append(island)
    main_pane = max(patches, key=lambda patch: sum(face.calc_area() for face in patch))
    for face in main_pane:
        face.material_index = glass_slot
        face.smooth = True
        window_area[index][side] += face.calc_area()
        window_patches[face] = (index, side)

for face in mesh.faces:
    if face not in window_patches:
        center = face.calc_center_median()
        if abs(center.x) < .60 and -2.30 < center.y < 2.27 and center.z > .11:
            inverted = []
            for vertex in reversed(tuple(face.verts)):
                if vertex not in liner_indices:
                    x, y, z = vertex.co
                    liner_indices[vertex] = len(liner_vertices)
                    wall_x = fair_cockpit_side(x * .978, y, z - .010)
                    liner_vertices.append((wall_x if x >= 0. else -wall_x, y, z - .010))
                inverted.append(liner_indices[vertex])
            liner_faces.append(inverted)

assert all(min(port, starboard) > .018 and abs(port-starboard) < .008
           for port, starboard in window_area), window_area
assert len(liner_faces) > 100
contour_error = max(host_tree.find_nearest(vertex.co)[3] for vertex in mesh.verts)
assert contour_error < .0001, ("Outer hull contour changed", contour_error)
# Close the sloped space between the pressed canopy and the lower wall sills.
wall_stations = [
    (-2.19, .215, .196), (-2.03, .226, .196), (-1.50, .226, .196),
    (-1.10, .226, .196), (-.88, .392, .234), (-.53, .392, .260),
    (-.10, .392, .263), (.70, .392, .263), (1.40, .392, .263),
    (1.83, .392, .263), (2.17, .255, .240), (2.27, .255, .225),
]
wall_sections = [wall_stations[0]]
for left, right in zip(wall_stations, wall_stations[1:]):
    start, start_sill, start_height = left
    end, end_sill, end_height = right
    sections = ceil((end - start) / .06)
    for step in range(1, sections + 1):
        t = step / sections
        blend = smoothstep(t)
        wall_sections.append((start + (end - start) * t,
                              start_sill + (end_sill - start_sill) * blend,
                              start_height + (end_height - start_height) * blend))
for side in (-1, 1):
    index = len(liner_vertices)
    for y, sill, height in wall_sections:
        height += .020 * smoothstep((y + 2.19) / .27) * smoothstep((-1.12 - y) / .36)
        hit = host_tree.ray_cast(Vector((0, y, height)), Vector((side, 0, 0)))[0]
        assert hit is not None, (side, y, height)
        wall_x = fair_cockpit_side(hit.x * .982, y, height)
        liner_vertices.extend(((side*(sill-.010), y, -.144), (side*wall_x, y, height)))
    for i in range(len(wall_sections)-1):
        face = tuple(index + i*2 + j for j in (0, 2, 3, 1))
        liner_faces.append(face if side < 0 else tuple(reversed(face)))

# Join the wall roots under the walking deck so the room has a closed lower skin.
first_floor_face = len(liner_faces)
index = len(liner_vertices)
for y, sill, _ in wall_sections:
    liner_vertices.extend(((-sill, y, -.144), (sill, y, -.144)))
for i in range(len(wall_sections)-1):
    liner_faces.append(tuple(index + i*2 + j for j in (0, 1, 3, 2)))

liner_tree = BVHTree.FromPolygons([Vector(point) for point in liner_vertices], liner_faces)
closure_rays = 0
for y in (-2., -1.55, -1., -.60, -.20, .30, .85, 1.40, 1.85, 2.12):
    for x, z, dz in ((0., -.09, 0.), (0., .04, -.25), (0., -.04, -.80), (0., 0., -2.)):
        for side in (-1, 1):
            hit = liner_tree.ray_cast(Vector((x, y, z)), Vector((side, 0., dz)), 1.)[0]
            assert hit is not None, ("Unsealed lower hull", y, side, z, dz)
            closure_rays += 1
rim_edges = [[] for _ in range(len(window_bands)*2)]
for edge in mesh.edges:
    selected = [window_patches[face] for face in edge.link_faces if face in window_patches]
    if len(edge.link_faces) == 2 and len(selected) == 1:
        index, side = selected[0]
        rim_edges[index*2+side].append(tuple(edge.verts))


def ordered_rim(edges):
    neighbors = {}
    for a, b in edges:
        neighbors.setdefault(a, set()).add(b)
        neighbors.setdefault(b, set()).add(a)
    assert neighbors and all(len(adjacent) == 2 for adjacent in neighbors.values())
    start = min(neighbors, key=lambda vertex: (vertex.co.y, vertex.co.x, vertex.co.z))
    chain = [start]
    previous = start
    current = min(neighbors[start], key=lambda vertex: tuple(vertex.co))
    while current != start:
        chain.append(current)
        current, previous = next(vertex for vertex in neighbors[current] if vertex != previous), current
    assert len(chain) == len(neighbors)
    return [vertex.co.copy() for vertex in chain]


rims = [ordered_rim(edges) for edges in rim_edges]
uv = mesh.loops.layers.uv.active
if uv:
    for face in mesh.faces:
        a, b, c = [loop[uv].uv.copy() for loop in face.loops]
        if abs((b-a).cross(c-a)) < 1.e-9:
            face.loops[1][uv].uv = a + Vector((.0005, 0))
            face.loops[2][uv].uv = a + Vector((0, .0005))
mesh.to_mesh(shell.data)
mesh.free()
shell.data.update()
custom_normals = [None] * len(shell.data.loops)
for face in shell.data.polygons:
    _, _, original_index, separation = host_tree.find_nearest(face.center)
    assert separation < .002, ("Exterior face is off the smoothed source skin", separation)
    original = host.data.polygons[original_index]
    triangle = [reference_positions[index] for index in original.vertices]
    normals = [host.data.corner_normals[index].vector for index in original.loop_indices]
    for index in face.loop_indices:
        point = shell.data.vertices[shell.data.loops[index].vertex_index].co
        custom_normals[index] = barycentric_transform(point, *triangle, *normals).normalized()
shell.data.normals_split_custom_set(custom_normals)

liner_mesh = bpy.data.meshes.new("Zodiac inward-facing pressure shell")
liner_mesh.from_pydata(liner_vertices, [], liner_faces)
assert not liner_mesh.validate()
for polygon in liner_mesh.polygons[:first_floor_face]:
    polygon.use_smooth = True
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

for rim in rims:
    curve = bpy.data.curves.new("Continuous glazing gasket", "CURVE")
    curve.dimensions = "3D"
    curve.bevel_depth = .007
    curve.bevel_resolution = 2
    path = curve.splines.new("POLY")
    path.points.add(len(rim)-1)
    path.use_cyclic_u = True
    for point, (x, y, z) in zip(path.points, rim):
        point.co = (x*.989, y, z-.005, 1.)
    frame = bpy.data.objects.new(curve.name, curve)
    bpy.context.scene.collection.objects.link(frame)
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

# The stock dark cheek recesses read as torn plating from head-on. A shaped
# flange and louvres give both openings a clear, matching manufactured edge.
intake_color = modelkit.material("ZodiacNoseIntake", (.065, .093, .12), .50, .38)
front_parts = []
outline = [(.401, -2.142, -.098), (.481, -1.850, -.085),
           (.519, -1.772, -.045), (.519, -1.772, .128),
           (.482, -1.876, .166), (.401, -2.142, .187),
           (.391, -2.161, .132), (.391, -2.161, -.064)]
for side in (-1., 1.):
    outer = [Vector((side*x, y, z)) for x, y, z in outline]
    mid = sum(outer, Vector()) / len(outer)
    inner = [mid.lerp(point, .81) + Vector((0., .012, 0.)) for point in outer]
    vertices = outer + inner
    n = len(outer)
    faces = [(i, (i+1)%n, (i+1)%n+n, i+n) for i in range(n)] + [tuple(range(n, 2*n))]
    if side < 0:
        faces = [tuple(reversed(face)) for face in faces]
    plate = bpy.data.meshes.new("Press-formed cheek vent")
    plate.from_pydata(vertices, [], faces)
    plate.update()
    vent = bpy.data.objects.new(plate.name, plate)
    bpy.context.scene.collection.objects.link(vent)
    plate.materials.append(metal)
    plate.materials.append(intake_color)
    plate.polygons[-1].material_index = 1
    front_parts.append(vent)
    thickness = vent.modifiers.new("Formed flange thickness", "SOLIDIFY")
    thickness.thickness = .008
    for z in (-.038, -.002, .034, .070, .106, .142):
        a = Vector((side*.411, -2.102, z))
        b = Vector((side*.498, -1.822, z+.003))
        blade = modelkit.cylinder("Intake louvre", .0065, (b-a).length, (a+b)/2, segments=8)
        blade.rotation_euler = (b-a).to_track_quat("Z", "Y").to_euler()
        blade.data.materials.append(metal)
        front_parts.append(blade)

select([shell] + antenna_parts + front_parts)
bpy.ops.object.convert(target="MESH")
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
    "closed_glazing_gaskets": len(rims),
    "maximum_outer_contour_change_metres": contour_error,
    "maximum_nose_smoothing_displacement_metres": nose_smoothing,
    "sealed_lower_hull_rays": closure_rays,
    "matched_cheek_intakes": 2,
    "cylindrical_antennae": len(antennae),
}
(output / "ZodiacWindowFit.json").write_text(json.dumps(model_report, indent=2), encoding="utf-8")
bpy.context.preferences.filepaths.save_version = 0
bpy.ops.wm.save_as_mainfile(filepath=str(output / "Zodiac-Terellian-Windowed.blend"))
