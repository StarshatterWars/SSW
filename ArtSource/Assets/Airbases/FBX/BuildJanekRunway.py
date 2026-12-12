"""Keep Base1's flight surfaces and build a wider apron with graded shoulders."""
import json
from math import atan, degrees
from pathlib import Path
import sys

import bmesh
import bpy
from mathutils import Vector


source = Path(__file__).resolve().parent
output = Path(sys.argv[sys.argv.index("--") + 1]) if "--" in sys.argv else source
output.mkdir(parents=True, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(source / "Base1.fbx"))
runway = next(obj for obj in bpy.context.scene.objects if obj.type == "MESH")

# Base1 is authored in metres. Janek's legacy surface presentation uses a
# 4x ship scale, so one source metre spans 400 simulation metres at this site.
source_to_site = 400.
deck_z = .0396
soil_z = -.0055
shoulder = .50
apron_west, apron_east = .28, 1.70
apron_south, apron_north = 5.10, 7.0486

mesh = bmesh.new()
mesh.from_mesh(runway.data)
mesh.transform(runway.matrix_world)
runway.matrix_world.identity()
uv = mesh.loops.layers.uv.verify()
replacement = []
runways = []
for face in mesh.faces:
    vertices = [v.co for v in face.verts]
    if any(v.z > .06 for v in vertices):
        replacement.append(face)
    elif all(.279 < v.x < 1.282 and v.y > 5.33 for v in vertices):
        replacement.append(face)
    else:
        runways.append(tuple(tuple(v) for v in vertices))

# Include the bases of the removed buildings and domes. These are the only
# low faces wholly outside the two runway corridors.
low_building_faces = []
for face in mesh.faces:
    if face in replacement:
        continue
    vertices = [v.co for v in face.verts]
    if (all(1.69 < v.x < 2.77 and -.42 < v.y < 2.72 for v in vertices) or
        all(v.x < -5.05 and 1.32 < v.y < 3.26 for v in vertices)):
        low_building_faces.append(face)
        runways.remove(tuple(tuple(v) for v in vertices))
replacement.extend(low_building_faces)
bmesh.ops.delete(mesh, geom=replacement, context="FACES")
for vertex in list(mesh.verts):
    if not vertex.link_faces:
        mesh.verts.remove(vertex)
assert len(mesh.faces) == len(runways) == 16, (len(mesh.faces), len(runways))
assert {tuple(tuple(v.co) for v in face.verts) for face in mesh.faces} == set(runways)


def add_surface(points, coordinates):
    face = mesh.faces.new([mesh.verts.new(Vector(point)) for point in points])
    face.material_index = 0
    for loop, coordinate in zip(face.loops, coordinates, strict=True):
        loop[uv].uv = coordinate
    return face


inner = [(apron_west, apron_south, deck_z), (apron_east, apron_south, deck_z),
         (apron_east, apron_north, deck_z), (apron_west, apron_north, deck_z)]
outer = [(apron_west, apron_south - shoulder, soil_z),
         (apron_east + shoulder, apron_south - shoulder, soil_z),
         (apron_east + shoulder, apron_north + shoulder, soil_z),
         (apron_west, apron_north + shoulder, soil_z)]
quads = [add_surface(inner, ((.619, .323), (.819, .323), (.819, .005), (.619, .005)))]
for i in range(3):
    j = i + 1
    quads.append(add_surface((outer[i], outer[j], inner[j], inner[i]),
                             ((.65, .14), (.78, .14), (.78, .23), (.65, .23))))
mesh.normal_update()
assert all(face.normal.z > .98 for face in quads)
mesh.to_mesh(runway.data)
mesh.free()
runway.name = "SM_JanekRunwayAndApron"
bpy.ops.object.select_all(action="DESELECT")
runway.select_set(True)
bpy.context.view_layer.objects.active = runway
bpy.ops.export_scene.fbx(filepath=str(output / (runway.name + ".fbx")),
                         use_selection=True, add_leaf_bones=False, bake_anim=False,
                         mesh_smooth_type="FACE")
(output / "JanekRunwayFit.json").write_text(json.dumps({
    "original_runway_faces": len(runways),
    "apron_width_metres": (apron_east - apron_west) * source_to_site,
    "apron_length_metres": (apron_north - apron_south) * source_to_site,
    "graded_shoulder_metres": shoulder * source_to_site,
    "graded_shoulder_slope_degrees": degrees(atan((deck_z - soil_z) / shoulder)),
}, indent=2), encoding="utf-8")
