"""Generate the Orion loadout-bay cart in metres."""
from pathlib import Path
from math import radians, sin, cos, pi
import bpy

bpy.ops.wm.read_factory_settings(use_empty=True)
out = Path(__file__).resolve().parent

def material(name, color):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*color, 1)
    return mat

steel = material("OrionTitanium", (.27,.34,.40))
blue = material("OrionArmorBlue", (.04,.13,.23))
black = material("OrionRubber", (.028,.036,.045))
amber = material("OrionCaution", (.86,.40,.06))

def box(name, xyz, dims, mat):
    bpy.ops.mesh.primitive_cube_add(size=1, location=xyz)
    obj = bpy.context.object
    obj.name = name
    obj.dimensions = dims
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    obj.data.materials.append(mat)
    bevel = obj.modifiers.new("Rounded edges", "BEVEL")
    bevel.width = .008
    bevel.segments = 3
    obj.modifiers.new("Face normals", "WEIGHTED_NORMAL")
    return obj

def cylinder(name, xyz, radius, depth, mat, rotation=(0, 0, 0)):
    bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=radius, depth=depth,
                                        location=xyz, rotation=rotation)
    obj = bpy.context.object
    obj.name = name
    obj.data.materials.append(mat)
    for polygon in obj.data.polygons:
        polygon.use_smooth = len(polygon.vertices) == 4

for side in (-1, 1):
    box("Longitudinal rail", (0, side*.46, .33), (2.85,.12,.13), blue)
    box("Handle upright", (-1.37, side*.42, .67), (.065,.065,.65), steel)
    for x in (-1.17, 1.17):
        y = side*.46
        box("Caster assembly", (x,y,.23), (.15,.105,.10), steel)
        cylinder("Wheel tread", (x,y,.12), .12,.078, black, (pi/2,0,0))
        cylinder("Wheel hub", (x,y,.12), .058,.096, steel, (pi/2,0,0))
        box("Brake pedal", (x-.13,y,.16), (.11,.095,.033), amber)

for x in (-1.37,-.81,.81,1.37):
    box("Cross member", (x,0,.33), (.12,.94,.13), blue)
for x in (-1.43,1.43):
    box("Impact bumper", (x,0,.33), (.09,1.09,.095), black)
    box("Caution marker", (x,0,.382), (.078,.75,.011), amber)
cylinder("Push grip", (-1.37,0,.98), .038,.9, black, (pi/2,0,0))

def saddle(x, y):
    verts = []
    for i in range(21):
        angle = radians(-67 + 134*i/20)
        for dx, radius in ((-.08,.22),(.08,.22),(.08,.26),(-.08,.26)):
            verts.append((x+dx,y+sin(angle)*radius,.73-cos(angle)*radius))
    faces = [(3,2,1,0),(80,81,82,83)]
    for i in range(20):
        for j in range(4):
            a = i*4+j
            b = i*4+(j+1)%4
            faces.append((a,b,b+4,a+4))
    mesh = bpy.data.meshes.new("Padded cradle")
    mesh.from_pydata(verts,[],faces)
    mesh.update()
    mesh.materials.append(black)
    mesh.materials.append(steel)
    for poly in mesh.polygons:
        if poly.index >= 2:
            poly.material_index = int((poly.index-2)%4 != 0)
    obj = bpy.data.objects.new("Cradle",mesh)
    bpy.context.collection.objects.link(obj)
    box("Cradle foot", (x,y,.44), (.16,.20,.10), blue)

for x in (-.81,.81):
    for y in (-.245,.245):
        saddle(x,y)
bpy.ops.object.select_all(action="SELECT")
bpy.ops.wm.save_as_mainfile(filepath=str(out / "OrionMissileHandlingRack.blend"))
bpy.ops.export_scene.fbx(filepath=str(out / "SM_OrionMissileHandlingRack.fbx"),
                         use_selection=True, mesh_smooth_type="FACE")

