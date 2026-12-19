"""Remove only the embedded transverse hull sheet inside Main Engineering."""
from pathlib import Path
import bpy,bmesh
from mathutils import Vector
root=Path(__file__).resolve().parents[1]/'ArtSource/Assets/Orion'
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(root/'Windows/OrionHullCommandWindows.fbx'))
o,=bpy.context.scene.objects
bm=bmesh.new()
bm.from_mesh(o.data)
def sheet(f):return all(abs(v.co.x+829.29)<.035 for v in f.verts)
assert sum(sheet(f) for f in bm.faces)==14
for axis,value in [(1,-32.91),(1,32.91),(2,-24.09),(2,23.99)]:
    p=Vector((0,0,0))
    p[axis]=value
    n=Vector((0,0,0))
    n[axis]=1
    faces=[f for f in bm.faces if sheet(f)]
    geom=faces+list({e for f in faces for e in f.edges})+list({v for f in faces for v in f.verts})
    bmesh.ops.bisect_plane(bm,geom=geom,plane_co=p,plane_no=n,dist=.0001)
cut=[f for f in bm.faces if sheet(f) and abs(f.calc_center_median().y)<32.91 and -24.09<f.calc_center_median().z<23.99]
assert cut
bmesh.ops.delete(bm,geom=cut,context='FACES')
bm.to_mesh(o.data)
bm.free()
o.data.update()
bpy.context.view_layer.update()
for y in range(-32,33):
    for z in range(-24,24):
        assert not o.ray_cast(Vector((-828,y,z)),Vector((-1,0,0)),distance=3)[0],(y,z)
# Join fixed hardware to the visible hull. Keep the original origin and
# material indices, independent of the runtime drive emitters.
before=len(o.data.polygons)
slots=[m.name for m in o.data.materials]
bpy.ops.import_scene.fbx(filepath=str(root/'SM_OrionOutboardDrives.fbx'))
trim,=[a for a in bpy.context.scene.objects if a!=o]
count=len(trim.data.polygons)
trim.data.uv_layers.active.name=o.data.uv_layers.active.name
bpy.ops.object.select_all(action='SELECT')
bpy.context.view_layer.objects.active=o
bpy.ops.object.join()
assert len(o.data.polygons)==before+count
assert [m.name for m in o.data.materials][:len(slots)]==slots
assert len(o.data.materials)==len(slots)+4
print('HULL',before,count,[m.name for m in o.data.materials])
out=root/'Engineering'
out.mkdir(exist_ok=True)
bpy.ops.export_scene.fbx(filepath=str(out/'OrionHullCommandWindows.fbx'),axis_forward='-Y',axis_up='Z',apply_unit_scale=True,mesh_smooth_type='FACE',add_leaf_bones=False)
