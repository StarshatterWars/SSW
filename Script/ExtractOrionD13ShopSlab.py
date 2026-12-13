"""Extract the aligned starboard shop wing from Orion's Deck 13 slab source."""
from pathlib import Path
import sys
import bpy
import bmesh
from mathutils import Vector

sys.path.insert(0,'C:/Users/Carlo/.codex/skills/blender-modeler/scripts')
import render_views

root=Path('D:/SSW')
output=root/'ArtSource/Assets/Orion/Decks'
source,=[a for a in bpy.context.scene.objects if a.type=='MESH']
points=[source.matrix_world@v.co for v in source.data.vertices]
faces=[f for f in source.data.polygons if all(546.99<=points[i].x<=665.01
       and 106.99<=points[i].y<=145.01 for i in f.vertices)]
assert faces
indices=sorted(set(i for face in faces for i in face.vertices))
remap={index:new for new,index in enumerate(indices)}
top=max(points[i].z for i in indices)
center=Vector((606,126,top))
verts=[points[i]-center for i in indices]
name='Orion_D13_StarboardShopFloor'
mesh=bpy.data.meshes.new(name)
mesh.from_pydata(verts,[],[[remap[i] for i in f.vertices] for f in faces])
mesh.update()
assert not mesh.validate()
for material in source.data.materials:
    mesh.materials.append(material)
uv=mesh.uv_layers.new(name='OneMeterTiles')
for face,original in zip(mesh.polygons,faces):
    face.material_index=original.material_index
    for idx in face.loop_indices:
        p=verts[mesh.loops[idx].vertex_index]
        along=p.x if abs(face.normal.y)>=abs(face.normal.x) else p.y
        uv.data[idx].uv=(p.x,p.y) if abs(face.normal.z)>.5 else (along,p.z)
bm=bmesh.new()
bm.from_mesh(mesh)
assert all(e.is_manifold for e in bm.edges) and bm.calc_volume(signed=True)>0
bm.free()
for item in list(bpy.context.scene.objects):
    bpy.data.objects.remove(item,do_unlink=True)
obj=bpy.data.objects.new(name,mesh)
bpy.context.collection.objects.link(obj)
bpy.context.view_layer.objects.active=obj
obj.select_set(True)
assert abs(obj.dimensions.x-118)<.01 and abs(obj.dimensions.y-38)<.01
assert .32<obj.dimensions.z<.34
for x,y in ((575,119.7),(575,124.1),(607,124.1),(640,124.1)):
    hit,p,_,_=obj.ray_cast(Vector((x-606,y-126,1)),Vector((0,0,-1)),distance=2)
    assert hit and abs(p.z)<.01,(x,y)
bpy.ops.wm.save_as_mainfile(filepath=str(output/(name+'.blend')))
bpy.ops.export_scene.fbx(filepath=str(output/(name+'.fbx')),use_selection=True,
                         axis_forward='-Y',axis_up='Z',apply_unit_scale=True,add_leaf_bones=False)
render_views.run(str(root/'Saved/Automation/OrionD13ShopFloorViews'),mode='clay',res=256)
print(f'ORION_D13_SHOP_SLAB_CHECKED {tuple(obj.dimensions)}')
