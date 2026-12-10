"""Build Orion's modular GROPOS lane equipment. Dimensions are in metres."""
from math import cos, pi, sin
from pathlib import Path

import bpy
from mathutils import Vector


OUT = Path(__file__).resolve().parent
bpy.ops.wm.read_factory_settings(use_empty=True)


def material(name, color, metallic=0.0, roughness=0.5):
    result = bpy.data.materials.new(name)
    result.diffuse_color = (*color, 1.0)
    result.use_nodes = True
    shader = result.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = result.diffuse_color
    shader.inputs["Metallic"].default_value = metallic
    shader.inputs["Roughness"].default_value = roughness
    return result


gunmetal = material("OrionGunmetal", (0.075, 0.105, 0.14), 0.72)
titanium = material("OrionTitanium", (0.28, 0.34, 0.39), 0.75)
blue = material("OrionArmorBlue", (0.035, 0.12, 0.23), 0.55)
rubber = material("OrionBaffle", (0.035, 0.046, 0.052), roughness=0.85)
amber = material("OrionCaution", (0.85, 0.37, 0.055))
cyan = material("OrionButtonFace", (0.055, 0.58, 0.77))
paper = material("OrionTargetLight", (0.64, 0.68, 0.67))
ink = material("OrionTargetDark", (0.16, 0.22, 0.27))


def box(name, position, dimensions, mat, bevel=0.008):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=position)
    obj = bpy.context.object
    obj.name = name
    obj.dimensions = dimensions
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    obj.data.materials.append(mat)
    modifier = obj.modifiers.new("Machined edge", "BEVEL")
    modifier.width = bevel
    modifier.segments = 3
    modifier = obj.modifiers.new("Face normals", "WEIGHTED_NORMAL")
    return obj


def export(name, parts):
    bpy.ops.object.select_all(action="DESELECT")
    for part in parts:
        part.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.export_scene.fbx(filepath=str(OUT / (name + ".fbx")), use_selection=True,
                             object_types={"MESH"}, mesh_smooth_type="FACE")


divider = [
    box("Bolted deck shoe", (0, 0, .035), (1.56, .32, .07), titanium),
    box("Acoustic core", (0, 0, .96), (1.42, .13, 1.82), rubber),
    box("Fore upright", (.69, 0, .96), (.11, .20, 1.82), gunmetal),
    box("Aft upright", (-.69, 0, .96), (.11, .20, 1.82), gunmetal),
    box("Capped upper brace", (0, 0, 1.865), (1.54, .21, .09), titanium),
]
for side in (-1, 1):
    divider.append(box("Blue service section", (0, side * .067, .40), (1.26, .03, .44), blue))
    divider.append(box("Caution inset", (0, side * .085, .61), (1.24, .012, .028), amber, .003))
for x in (-.62, .62):
    for y in (-.11, .11):
        divider.append(box("Deck fastener", (x, y, .075), (.055, .055, .025), gunmetal, .003))
export("SM_OrionGroposLaneDivider", divider)

button = [
    box("Button mounting plate", (.012, 0, 0), (.024, .17, .22), titanium),
    box("Recessed button housing", (-.018, 0, 0), (.045, .133, .185), gunmetal),
    box("Target retrieval switch", (-.044, 0, -.015), (.018, .084, .083), cyan),
    box("Lane status strip", (-.043, 0, .054), (.014, .081, .014), amber, .002),
]
export("SM_OrionGroposRetrievalButton", button)

# Ring boundaries match the native scoring bands. The board is front-facing along local -X.
points = [(-.021, 0, 0)]
segments = 64
for ring in range(1, 11):
    radius = .03 * ring
    points.extend((-.021, radius * cos(2*pi*i/segments), radius * sin(2*pi*i/segments))
                  for i in range(segments))
faces = [(0, 1 + (i + 1) % segments, 1 + i) for i in range(segments)]
for ring in range(1, 10):
    inner = 1 + (ring - 1) * segments
    outer = inner + segments
    faces.extend((inner+i, inner+(i+1)%segments, outer+(i+1)%segments, outer+i) for i in range(segments))
mesh = bpy.data.meshes.new("Ten scoring rings")
mesh.from_pydata(points, [], faces)
mesh.update()
face = bpy.data.objects.new("Ten scoring rings", mesh)
bpy.context.collection.objects.link(face)
for mat in (cyan, paper, ink):
    mesh.materials.append(mat)
for index, polygon in enumerate(mesh.polygons):
    ring = index // segments
    polygon.material_index = 0 if ring == 0 else 1 + ring % 2
target = [
    box("Replaceable target backing", (0, 0, 0), (.04, .68, .74), rubber),
    box("Upper carrier jaw", (0, 0, .38), (.12, .44, .08), gunmetal),
    box("Overhead rail carriage", (0, 0, .49), (.26, .23, .14), titanium),
    face,
]
export("SM_OrionGroposRailTarget", target)

for part in button:
    part.location += Vector((-.65, -.42, 1.15))
for part in target:
    part.location += Vector((2.2, -.80, 1.36))
bpy.ops.wm.save_as_mainfile(filepath=str(OUT / "OrionGroposRange.blend"))
