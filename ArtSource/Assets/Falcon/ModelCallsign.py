"""Generate paired Falcon stencil panels. Blender metres, Unreal centimetres."""
import math
from pathlib import Path
import bpy
from mathutils import Vector
root=Path(__file__).resolve().parent
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(root/'Falcon-HullRef.fbx'))
hull,=[o for o in bpy.context.scene.objects if o.type=='MESH']
v,faces,ids=[],[],[]
for side in (-1,1):
    origin=Vector((side*.16245,.66,.0865))
    normal=Vector((side,.034,.889)).normalized()
    u=Vector((-side*.034,1,0)).normalized()
    up=normal.cross(u)*side
    def plate(loop,depth,mat):
        top=[]
        for x,y in loop:
            top.append(len(v))
            v.append(origin+x*u+y*up+depth*normal)
        if side<0:top.reverse()
        faces.append(top)
        ids.append(mat)
    def surround(w,h,c,d,mat):
        loop=[(-w+c,-h),(w-c,-h),(w,-h+c),(w,h-c),(w-c,h),(-w+c,h),(-w,h-c),(-w,-h+c)]
        plate(loop,d,mat)
        for x,y in loop:
            point=origin+x*u+y*up
            hit=hull.ray_cast(hull.matrix_world.inverted()@(point+normal*.04),hull.matrix_world.inverted().to_3x3()@-normal)
            assert hit[0] and abs(((hull.matrix_world@hit[1])-point).dot(normal))<.002
    surround(.102,.023,.005,.0007,0)
    surround(.100,.021,.004,.0011,1)
    for x in (-.093,.093):
        for y in (-.014,.014):
            plate([(x+.0019*math.cos(i*math.pi/4),y+.0019*math.sin(i*math.pi/4)) for i in range(8)],.0016,0)
    for i in range(3):
        x=.106+i*.006
        plate([(x,-.009),(x+.003,-.009),(x+.009,.009),(x+.006,.009)],.0012,0)
name='SM_FalconCallsignPanels'
m=bpy.data.meshes.new(name)
m.from_pydata(v,[],faces)
m.update()
obj=bpy.data.objects.new(name,m)
bpy.context.collection.objects.link(obj)
for n in ('Falcon_Titanium','Falcon_HeatShield'):m.materials.append(bpy.data.materials.new(n))
for p,i in zip(m.polygons,ids):p.material_index=i
bpy.ops.object.select_all(action='DESELECT')
obj.select_set(True)
bpy.context.view_layer.objects.active=obj
bpy.ops.export_scene.fbx(filepath=str(root/(name+'.fbx')),use_selection=True,bake_anim=False,mesh_smooth_type='FACE')
