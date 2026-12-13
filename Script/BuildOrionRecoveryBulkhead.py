"""Build Orion's mirrored-bay shutter bulkhead in metres with simple collision."""
from pathlib import Path

import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "ArtSource/GameFBX/OrionRecoveryBulkhead"
NAME = "SM_OrionRecoveryShutterBulkhead"
OPENING_WIDTH = 60.0
OPENING_HEIGHT = 19.2
HALF_BAY_WIDTH = 79.0
BAY_CEILING_HEIGHT = 40.0
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.scene.unit_settings.system = "METRIC"
bpy.context.preferences.filepaths.save_version = 0
OUTPUT.mkdir(parents=True, exist_ok=True)


def material(name, color, roughness):
    result = bpy.data.materials.new(name)
    result.diffuse_color = (*color, 1)
    result.use_nodes = True
    shader = result.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = (*color, 1)
    shader.inputs["Roughness"].default_value = roughness
    shader.inputs["Metallic"].default_value = .8
    return result


armor = material("FrameArmor", (.12, .18, .25), .42)
recess = material("FrameRecess", (.035, .053, .071), .52)
titanium = material("FrameTitanium", (.31, .40, .50), .37)
pieces = []
collisions = []


def block(name, bounds, finish=None, collision=False):
    x0, x1, y0, y1, z0, z1 = bounds
    center = ((x0+x1)/2, (y0+y1)/2, (z0+z1)/2)
    bpy.ops.mesh.primitive_cube_add(size=1, location=center)
    part = bpy.context.object
    part.name = name
    part.dimensions = (x1-x0, y1-y0, z1-z0)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    if collision:
        collisions.append(part)
        part.display_type = "WIRE"
        part.hide_render = True
        return
    part.data.materials.append(finish)
    bevel = part.modifiers.new("Machined edges", "BEVEL")
    bevel.width = .08
    bevel.segments = 3
    bevel.harden_normals = True
    normals = part.modifiers.new("Planar face normals", "WEIGHTED_NORMAL")
    normals.keep_sharp = True
    for modifier in (bevel, normals):
        bpy.ops.object.modifier_apply(modifier=modifier.name)
    pieces.append(part)


def mirror_range(sign, a, b):
    return sorted((sign*a, sign*b))


for sign in (-1, 1):
    x0,x1 = mirror_range(sign, OPENING_WIDTH / 2, HALF_BAY_WIDTH)
    jamb = (x0,x1,-2.65,2.65,-.10,19.2)
    block("Hull jamb", jamb, armor)
    block(f"UCX_{NAME}_{len(collisions):02}", jamb, collision=True)
    x0,x1 = mirror_range(sign, 30.0, 31.15)
    block("Recessed shutter guide", (x0,x1,-1.10,1.10,0.0,19.24), recess)
    for face in (-1,1):
        y0,y1 = mirror_range(face,2.61,2.92)
        x0,x1 = mirror_range(sign,30.2,31.05)
        block("Titanium guide cover", (x0,x1,y0,y1,.28,19.24), titanium)
        x0,x1 = mirror_range(sign,32.5,36.75)
        for height in (1.25,7.0,12.75):
            block("Jamb reinforcement plate", (x0,x1,y0,y1,height,height+4.8), armor)
        for span in (43., 56., 69.):
            x0,x1 = mirror_range(sign, span, span + .42)
            block("Outer bulkhead panel seam", (x0,x1,y0,y1,.30,19.2), recess)

header = (-HALF_BAY_WIDTH,HALF_BAY_WIDTH,-2.65,2.65,OPENING_HEIGHT,BAY_CEILING_HEIGHT)
block("Continuous load header", header, armor)
block(f"UCX_{NAME}_{len(collisions):02}", header, collision=True)
block("Upper shutter pocket", (-30.4,30.4,-1.1,1.1,19.2,20.5), recess)
for face in (-1,1):
    y0,y1 = mirror_range(face,2.61,2.89)
    block("Titanium header lip", (-31.05,31.05,y0,y1,19.2,19.95), titanium)
    for x in (-31,-22,-13,-4,4,13,22,31):
        block("Header reinforcing rib", (x-.45,x+.45,y0,y1,20.60,25.65), armor)

bpy.ops.object.select_all(action="DESELECT")
for part in pieces:
    part.select_set(True)
bpy.context.view_layer.objects.active = pieces[0]
bpy.ops.object.join()
frame = bpy.context.object
frame.name = NAME
bpy.context.scene.cursor.location = (0,0,0)
bpy.ops.object.origin_set(type="ORIGIN_CURSOR")

vertices = [frame.matrix_world @ v.co for v in frame.data.vertices]
assert all(abs(v.x) >= OPENING_WIDTH/2-.001 or v.z >= OPENING_HEIGHT-.001 for v in vertices)
assert min(v.x for v in vertices) == -max(v.x for v in vertices)
assert max(v.x for v in vertices) == HALF_BAY_WIDTH
assert max(v.z for v in vertices) == BAY_CEILING_HEIGHT
assert len(collisions) == 3
for part in collisions:
    part.select_set(True)
bpy.ops.export_scene.fbx(filepath=str(OUTPUT / f"{NAME}.fbx"), use_selection=True,
                         object_types={"MESH"}, bake_anim=False)
bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / "OrionRecoveryShutterBulkhead.blend"))
print(f"RECOVERY_BULKHEAD_MODEL {OPENING_WIDTH:g} x {OPENING_HEIGHT:g} m opening, {len(vertices)} vertices")
