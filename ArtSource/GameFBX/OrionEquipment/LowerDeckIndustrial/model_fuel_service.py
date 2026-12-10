"""Redress Proxima's hangar hose and valve into a deck-bolted Orion fuel stand."""
import sys
from pathlib import Path

import bpy
from mathutils import Matrix, Vector
from math import pi

out = Path(__file__).resolve().parent
donors = Path(sys.argv[sys.argv.index("--")+1])
sys.path.insert(0, str(Path.home()/".codex/skills/blender-modeler/scripts"))
import modelkit as mk

bpy.ops.wm.read_factory_settings(use_empty=True)
steel = mk.material("OrionFuelGunmetal", (.13,.19,.24), .32, .72)
trim = mk.material("OrionFuelTitanium", (.29,.36,.41), .31, .82)
rubber = mk.material("OrionFuelHose", (.035,.044,.052), .63, .05)
amber = mk.material("OrionFuelSafetyAmber", (.67,.32,.055), .45, .24)


def panel(name, size, center, material, bevel=.015):
    part = mk.box(name, size, center)
    mk.finish(part, bevel=bevel, segments=2)
    part.data.materials.append(material)
    return part


def donor(name, center, rotation, target_size, materials, simplify=None):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.fbx(filepath=str(donors/f"{name}.fbx"))
    imported = set(bpy.data.objects)-before
    part = max((obj for obj in imported if obj.type=="MESH" and not obj.name.startswith("UCX")),
               key=lambda obj: len(obj.data.polygons))
    matrix = part.matrix_world.copy()
    part.parent = None
    part.matrix_world = Matrix.Identity(4)
    part.data.transform(matrix)
    part.data.transform(rotation.to_4x4())
    low = Vector(tuple(min(v.co[i] for v in part.data.vertices) for i in range(3)))
    high = Vector(tuple(max(v.co[i] for v in part.data.vertices) for i in range(3)))
    scaling = Matrix.Diagonal(Vector(tuple(target_size[i]/(high-low)[i] for i in range(3))+(1,)))
    part.data.transform(Matrix.Translation(Vector(center))@scaling@Matrix.Translation(-(low+high)/2))
    for obj in imported-{part}:
        bpy.data.objects.remove(obj, do_unlink=True)
    for index, material in enumerate(materials):
        part.data.materials[index] = material
    if simplify:
        bpy.context.view_layer.objects.active = part
        modifier = part.modifiers.new("Hangar instancing reduction","DECIMATE")
        modifier.ratio = simplify
        bpy.ops.object.modifier_apply(modifier=modifier.name)
    return part


panel("Welded pedestal", (1.66,.72,.14), (0,0,.07), steel)
panel("Reinforced upright", (1.41,.37,1.73), (0,-.105,.975), steel,.035)
panel("Hose tray", (1.47,.32,1.27), (0,.11,.81), trim,.035)
panel("Header amber stripe", (1.35,.025,.068), (0,.098,1.78), amber,.006)
for x in (-.73,.73):
    for y in (-.24,.24):
        bolt = mk.cylinder("Deck bolt", .042,.042,(x,y,.153),segments=6)
        bolt.data.materials.append(trim)
    panel("Service bracket",(.10,.39,.13),(x,.11,.24),steel)
donor("SM_Hose",(0,.23,.81),Matrix.Rotation(pi/2,3,"X"),(1.25,.22,1.13),[rubber],.27)
donor("SM_Small_Pipe_Valve",(.39,.12,1.60),Matrix.Identity(3),(.31,.38,.29),[trim,amber])
for x in (-.42,-.19):
    coupling = mk.cylinder("Fuel drop coupling",.064,.31,(x,.17,1.55),segments=16)
    coupling.data.materials.append(trim)
    collar = mk.cylinder("Safety-coded collar",.078,.074,(x,.17,1.51),segments=16)
    collar.data.materials.append(amber)
header = mk.cylinder("Feed manifold",.077,1.04,(0,.12,1.69),rotation=(0,90,0),segments=20)
header.data.materials.append(trim)
donor("SM_Pipe_Tee_8",(-.19,.14,1.68),Matrix.Identity(3),(.25,.24,.24),[trim])

parts = [o for o in bpy.context.scene.objects if o.type=="MESH"]
bpy.ops.object.select_all(action="DESELECT")
for part in parts:
    part.select_set(True)
bpy.context.view_layer.objects.active = parts[0]
bpy.ops.object.convert(target="MESH")
bpy.ops.object.join()
asset = bpy.context.object
asset.name = "SM_OrionFuelServiceStand"
bpy.context.scene.cursor.location = (0,0,0)
bpy.ops.object.origin_set(type="ORIGIN_CURSOR")
assert all(abs(a-b)<.035 for a,b in zip(asset.dimensions,(1.66,.72,1.84))), asset.dimensions
assert 1000 < len(asset.data.polygons) < 11000
bpy.ops.wm.save_as_mainfile(filepath=str(out/"SM_OrionFuelServiceStand.blend"))
bpy.ops.export_scene.fbx(filepath=str(out/"SM_OrionFuelServiceStand.fbx"),use_selection=True,
                         add_leaf_bones=False,bake_anim=False,mesh_smooth_type="FACE")
