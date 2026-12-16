"""Run in Blender 4.1 with the Proxima FBX exports listed in donors.json under Saved/OrionDonor. Local -Y is the service face."""
import bpy as b
from mathutils import Vector,Matrix
from math import pi
from pathlib import Path
out=Path(__file__).resolve().parent
root=out.parents[3]/'Saved/OrionDonor'
b.ops.wm.read_factory_settings(use_empty=True)
mats={}
for name,color in dict(Blue=(.044,.15,.33),Graphite=(.044,.061,.085),Titanium=(.45,.53,.62),Marker=(.89,.52,.07)).items():
    m=b.data.materials.new('OrionIndustrial'+name)
    m.diffuse_color=(*color,1)
    mats[name]=m
def add(o,name):
    o.data.materials.clear()
    o.data.materials.append(mats[name])
    parts.append(o)
    return o
def box(x,y,z,w,d,h,mat):
    b.ops.mesh.primitive_cube_add(size=1,location=(x,y,z))
    o=add(b.context.object,mat)
    o.dimensions=(w,d,h)
    b.ops.object.transform_apply(location=False,rotation=False,scale=True)
    mod=o.modifiers.new('Rolled edge','BEVEL')
    mod.width=min(.013,min(w,d,h)*.18)
    mod.segments=2
    b.ops.object.modifier_apply(modifier=mod.name)
def donor(name,x,y,z,mat,scale=1,rz=0,rx=0):
    b.ops.import_scene.fbx(filepath=str(root/('SM_'+name+'.fbx')),use_image_search=False)
    o=add(next(o for o in b.context.selected_objects if o.type=='MESH'),mat)
    o.data.transform(Matrix.Rotation(rz,4,'Z')@Matrix.Rotation(rx,4,'X')@o.matrix_world)
    o.matrix_world=Matrix.Identity(4)
    v=[i.co for i in o.data.vertices]
    lo=Vector(min(p[k] for p in v) for k in range(3))
    hi=Vector(max(p[k] for p in v) for k in range(3))
    offset=(lo+hi)*.5
    offset.z=lo.z
    o.data.transform(Matrix.Scale(scale,4)@Matrix.Translation(-offset))
    o.location=(x,y,z)
    return (hi-lo)*scale
def base(w,d):
    box(0,0,.05,w,d,.10,'Graphite')
    box(0,0,.14,w-.08,d-.08,.08,'Blue')
    for s in (-1,1):
        for t in (-1,1):
            b.ops.mesh.primitive_cylinder_add(vertices=6,radius=.035,depth=.025,location=(s*(w/2-.1),t*(d/2-.1),.192))
            add(b.context.object,'Titanium')
        box(s*(w/2-.22),-d/2+.032,.14,.22,.022,.045,'Marker')
def finish(name):
    b.ops.object.select_all(action='DESELECT')
    for o in parts:o.select_set(True)
    b.context.view_layer.objects.active=parts[0]
    b.ops.object.join()
    o=b.context.object
    b.ops.object.transform_apply(location=True,rotation=True,scale=True)
    o.name=o.data.name='SM_Orion'+name
    # Reproject all faces for the solid industrial finishes, including the new hardware.
    b.ops.object.mode_set(mode='EDIT')
    b.ops.mesh.select_all(action='SELECT')
    b.ops.uv.cube_project(cube_size=1.0)
    b.ops.object.mode_set(mode='OBJECT')
    o.data.update()
    assert abs(min(v.co.z for v in o.data.vertices))<.001
    print('SHOP',o.name,tuple(round(d,3) for d in o.dimensions),len(o.data.polygons))
    b.ops.export_scene.fbx(filepath=str(out/(o.name+'.fbx')),use_selection=True,object_types={'MESH'},axis_forward='-Y',axis_up='Z',mesh_smooth_type='FACE',add_leaf_bones=False)
    parts.clear()
    return o
parts=[]
base(2.65,1.12)
for x in (-1,1):
    box(x,0,.54,.47,.86,.72,'Blue')
    for h in (.33,.54,.75):
        box(x,-.438,h,.4,.025,.17,'Graphite')
        box(x,-.465,h+.03,.21,.035,.026,'Titanium')
box(0,0,.94,2.7,1.14,.08,'Titanium')
box(0,.51,1.29,2.66,.075,.62,'Blue')
for i in range(12):box((i-5.5)*.208,.459,1.28,.144,.035,.055,'Graphite')
box(0,.42,1.61,2.7,.23,.06,'Graphite')
box(0,.3,1.61,2.42,.015,.03,'Marker')
# The handle hangs below the vise base. Align the circular foot to the tabletop.
donor('bench_vice_01',-.83,-.453,.98,'Graphite')
vise=parts[-1]
foot=min(v.co.z for v in vise.data.vertices if abs(v.co.x)>.062 and v.co.y>.00)
vise.location.z-=foot
donor('ratchet_wrench',.48,-.26,.98,'Titanium',1.25,pi*.36,pi/2)
for x in (-.25,.17):donor('Gearwheel',x,.09,.98,'Graphite',1.28)
bench=finish('FittingBench')
for asset,name,w,d,scale,angle in [('Machine','DriveServiceUnit',1.89,2.74,1,-pi/2),('Generator_2','PowerRegulator',2.26,2.49,1,0),('CableBox','CableStation',1.96,1.24,1,0),('Generator8','RotorStand',4.22,1.56,.72,0),('Generator5','FabricationCabinet',3.3,1.84,.72,0)]:
    base(w,d)
    dims=donor(asset,0,0,.18,'Titanium',scale,angle)
    assert dims.x<w and dims.y<d and dims.z<2.4
    if name=='FabricationCabinet':
        box(0,-.621,1.14,1.81,.396,.45,'Graphite')
        box(0,-.824,1.18,1.56,.018,.08,'Blue')
    finish(name)
# Two views of the completed assemblies.
sc=b.context.scene
sc.render.engine='BLENDER_WORKBENCH'
sc.display.shading.light='STUDIO'
sc.display.shading.show_cavity=True
sc.display.shading.color_type='MATERIAL'
sc.render.resolution_x=960
sc.render.resolution_y=550
sc.render.resolution_percentage=100
for i,o in enumerate(sorted(sc.objects,key=lambda o:o.name)):
    o.location=((i%3-1)*5.3,(i//3-.5)*6,0)
b.ops.object.camera_add()
cam=sc.camera=b.context.object
cam.data.type='ORTHO'
cam.data.ortho_scale=18
for i,dx in enumerate((.26,-.24)):
    d=Vector((dx,-1,.66)).normalized()
    cam.location=d*30+Vector((0,0,1))
    cam.rotation_euler=d.to_track_quat('Z','Y').to_euler()
    sc.render.filepath=str(root/('shop'+str(i)+'.png'))
    b.ops.render.render(write_still=True)
