"""Fit movable Falcon gear doors and an external boarding ladder to the reference."""
from pathlib import Path
import bmesh
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

root = Path(__file__).parent
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(root/"Falcon-HullRef.fbx"))
hull, = [item for item in bpy.context.scene.objects if item.type == "MESH"]
vertices = [hull.matrix_world @ vertex.co for vertex in hull.data.vertices]
surface = BVHTree.FromPolygons(vertices, [tuple(face.vertices) for face in hull.data.polygons])

metal = bpy.data.materials.new("Falcon_Titanium")
metal.diffuse_color = (.24, .29, .34, 1)
dark = bpy.data.materials.new("Falcon_HeatShield")
dark.diffuse_color = (.063, .074, .092, 1)

def underside(x, y):
    hit, _, _, _ = surface.ray_cast(Vector((x,y,-1)),Vector((0,0,1)))
    assert hit, (x,y)
    return hit.z

def door(name, hinge_x, y, inner_x, half_length):
    pivot = Vector((hinge_x,y,underside(hinge_x,y)))
    x0, x1 = sorted((hinge_x,inner_x))
    y0, y1 = y-half_length,y+half_length
    c = .013
    outline = [(x0+c,y0),(x1-c,y0),(x1,y0+c),(x1,y1-c),
               (x1-c,y1),(x0+c,y1),(x0,y1-c),(x0,y0+c)]
    points = [Vector((x,y,underside(x,y)+dz))-pivot
              for dz in (.003,-.007) for x,y in outline]
    faces = [tuple(range(8)),tuple(reversed(range(8,16)))]
    faces.extend((i,(i+1)%8,(i+1)%8+8,i+8) for i in range(8))
    data = bpy.data.meshes.new(name)
    data.from_pydata(points,[],faces)
    data.materials.append(metal)
    data.materials.append(dark)
    data.polygons[0].material_index = 1
    bm = bmesh.new()
    bm.from_mesh(data)
    assert all(edge.is_manifold for edge in bm.edges)
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
    bmesh.ops.triangulate(bm, faces=list(bm.faces))
    uv = bm.loops.layers.uv.verify()
    for face in bm.faces:
        axis = max(range(3), key=lambda i: abs(face.normal[i]))
        u, v = [i for i in range(3) if i != axis]
        for loop in face.loops:
            loop[uv].uv = (loop.vert.co[u] * 4, loop.vert.co[v] * 4)
    bm.to_mesh(data)
    bm.free()
    obj = bpy.data.objects.new(name,data)
    bpy.context.collection.objects.link(obj)
    return obj,pivot

def export(obj):
    bpy.ops.object.select_all(action="DESELECT")
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy.ops.export_scene.fbx(filepath=str(root/(obj.name+".fbx")),use_selection=True,
                             add_leaf_bones=False,bake_anim=False,mesh_smooth_type="FACE")

for side, label in ((-1,"Port"),(1,"Starboard")):
    for bay, hinge_x, y, inner_x, half in [
            ("Nose",side*.106,1.10,side*.004,.115),
            ("Main",side*.365,-.67,side*.172,.127)]:
        obj,pivot = door(f"SM_Falcon{bay}GearDoor{label}",hinge_x,y,inner_x,half)
        export(obj)
        obj.location = pivot
        print("FALCON_DOOR_PIVOT_CM",obj.name,(round(pivot.x*100,3),round(-pivot.y*100,3),round(pivot.z*100,3)))

def bar(name, start, end, radius, mat):
    direction = Vector(end)-Vector(start)
    bpy.ops.mesh.primitive_cylinder_add(vertices=10,radius=radius,depth=direction.length,
                                       location=(Vector(start)+Vector(end))/2)
    obj = bpy.context.object
    obj.name = name
    obj.rotation_euler = direction.to_track_quat("Z","Y").to_euler()
    obj.data.materials.append(mat)
    return obj

# A light aircraft ladder based on the Fenris ladder's paired rails and
# close-spaced rungs, with an upper return and a wider lower stance.
rails = []
for y in (-.045,.045):
    rails.append(bar("Ladder tubular rail",(-.056,y,0),(.018,y,.55),.007,metal))
    rails.append(bar("Ladder hook",(.018,y,.55),(.063,y,.55),.007,metal))
# Boot contacts in cm above the Falcon deck. The climb has three two-step
# loops, then a distinct platform transfer. Place the tread surface, not
# the cylinder centre, under each boot. Keep the original rails and hooks.
falcon_scale = 0.27 * 24.0 / 95.88 * 100
loop_rise = 55.5 * falcon_scale * 61.8 / (20.6 + 3 * 61.8 + 145.8)
rung_tops = [step + cycle * loop_rise for cycle in range(4) for step in (36., 65.)]
rung_tops.extend((301., 331.))
for top in rung_tops:
    z = top / (100 * falcon_scale) - .006
    x = -.056+.074*z/.55
    rails.append(bar("Ladder grip rung",(x,-.048,z),(x,.048,z),.006,dark))
bpy.ops.object.select_all(action="DESELECT")
for part in rails:
    part.select_set(True)
bpy.context.view_layer.objects.active=rails[0]
bpy.ops.object.join()
ladder=bpy.context.object
bpy.context.scene.cursor.location=(0,0,0)
bpy.ops.object.origin_set(type="ORIGIN_CURSOR")
ladder.name="SM_FalconBoardingLadder"
export(ladder)
ladder.location=(-.24,.69,-.370)
original_parts = set(bpy.context.scene.objects)
# Rails extend forward from the four station centers to meet the wing.
for x, z in ((-1.10,-.07),(-.93,-.05),(.93,-.05),(1.10,-.07)):
    tip = (x,-1.49,z+.013)
    nose = (x,-1.27,z+.013)
    mount = (x,-1.32,underside(x,-1.32)+.009)
    bar("Titanium store rail",tip,nose,.017,metal)
    bar("Wing attachment", (x,-1.32,z+.017),mount,.024,dark)
    for y in (-1.45,-1.37):
        bar("Rail retaining shoe",(x-.027,y,z+.012),(x+.027,y,z+.012),.008,metal)
parts = [obj for obj in bpy.context.scene.objects if obj not in original_parts]
bpy.ops.object.select_all(action="DESELECT")
for part in parts:
    part.select_set(True)
bpy.context.view_layer.objects.active=parts[0]
bpy.ops.object.join()
pylons=bpy.context.object
bpy.ops.object.origin_set(type="ORIGIN_CURSOR")
pylons.name="SM_FalconExternalStoreRails"
export(pylons)
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(root/"Falcon-Ground-Hardware.blend"))


