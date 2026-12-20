"""Run in Blender background. SSW Phalanx in GunPivot units, +X down the bore."""
from pathlib import Path
import bpy as b
from math import sin,cos,pi,sqrt
from mathutils import Vector
root=Path(__file__).resolve().parents[2]
out=root/'ArtSource/Assets/Turret/FBX'
b.ops.wm.read_factory_settings(use_empty=True)
s=b.context.scene
s.unit_settings.scale_length=.01
steel=(.21,.27,.34)
light=(.45,.52,.58)
black=(.023,.034,.048)
blue=(.034,.10,.22)
amber=(.88,.34,.031)
dark=(.069,.09,.12)
parts=[]
def finish(col,bevel=0):
    o=b.context.object
    if bevel:
        m=o.modifiers.new('Edge','BEVEL')
        m.width=bevel
        m.segments=2
        b.ops.object.modifier_apply(modifier=m.name)
    attr=o.data.color_attributes.new(name='Paint',type='BYTE_COLOR',domain='CORNER')
    for v in attr.data:v.color=(*col,1)
    parts.append(o)
def box(x,y,z,a,d,h,col,theta=0,bevel=.24):
    b.ops.mesh.primitive_cube_add(size=1,location=(x,y,z))
    o=b.context.object
    o.dimensions=(a,d,h)
    b.ops.object.transform_apply(location=False,rotation=False,scale=True)
    o.rotation_euler.y=theta
    finish(col,bevel)
def tube(x,y,z,r,l,col,side=False,n=32,edge=.23):
    b.ops.mesh.primitive_cylinder_add(vertices=n,radius=r,depth=l,location=(x,y,z),rotation=(pi/2,0,0) if side else (0,pi/2,0))
    finish(col,edge)
def export(name):
    b.ops.object.select_all(action='DESELECT')
    for o in parts:o.select_set(True)
    b.context.view_layer.objects.active=parts[0]
    b.ops.object.join()
    o=b.context.object
    b.ops.object.transform_apply(location=True,rotation=True,scale=True)
    o.name=name
    b.ops.object.mode_set(mode='EDIT')
    b.ops.mesh.select_all(action='SELECT')
    b.ops.uv.smart_project(island_margin=.002)
    b.ops.object.mode_set(mode='OBJECT')
    print(name,o.dimensions,len(o.data.polygons))
    b.ops.export_scene.fbx(filepath=str(out/(name+'.fbx')),use_selection=True,axis_forward='-Y',axis_up='Z',
        use_mesh_modifiers=True,mesh_smooth_type='FACE',add_leaf_bones=False,bake_anim=False,colors_type='SRGB')
    parts.clear()
    return o
# Armoured ball and stepped bearing covers
b.ops.mesh.primitive_uv_sphere_add(segments=40,ring_count=24,radius=55)
finish(dark)
for i in range(-4,5):
    y=i*10
    r=sqrt(58**2-y*y)
    tube(0,y,0,r,9.35,blue if abs(i)==3 else steel,True,36,.65)
for sign in [-1,1]:
    for y,r,d,col in [(46,38,6,black),(49,36,5,light),(52,32,3,dark),(54,26,3,blue),(56,19,3,black),(58,15,3,steel),(60,9,2,dark)]:
        tube(0,y*sign,0,r,d,col,True)
    for i in range(12):
        a=i*pi/6
        tube(29*cos(a),sign*54,29*sin(a),1.55,2,light,True,6,0)
        box(13*cos(a),sign*56,13*sin(a),19,2,1.55,steel,-a,0)
    box(0,sign*24,49,44,13,7,dark,0,.85)
    for i in range(7):box(i*5-15,sign*24,53,2.7,11,2,light,.18,0)
    y=sign*16.008
    for x,r,l,col in [(53,15,24,black),(59,14,15,steel),(66,14.4,3,light),(70,12.6,6,dark),(72,13,2,amber),(74,12,3,black)]:
        tube(x,y,0,r,l,col)
    for i in range(8):
        a=i*pi/4
        tube(59,y+13*cos(a),13*sin(a),1.5,12,light,False,8,0)
box(52,0,21,13,22,9,black,0,.8)
box(59,0,21,2,17,4,blue)
for y in [-6,0,6]:tube(60,y,21,1.45,1.8,amber,False,10,0)
body=export('SM_PhalanxHousing')
# Separate telescoping slide. Front lip exactly at 128.009.
for x,r,l,col in [(81,8,42,steel),(94,9,12,dark),(104,7.6,15,black),(114,8.4,12,steel),(121,8.8,3,amber),(121,8.65,2.2,black)]:
    tube(x,0,0,r,l,col,edge=.10)
# Open bore with an inset crown and dark inner wall.
rings=[(122,8.96),(126,8.96),(126,9.2),(128.009,9.2),(128.009,7.45),(127,6.6),(122,6.6)]
verts=[(x,r*cos(i*pi/16),r*sin(i*pi/16)) for x,r in rings for i in range(32)]
faces=[(j*32+i,j*32+(i+1)%32,(j+1)*32+(i+1)%32,(j+1)*32+i) for j in range(len(rings)-1) for i in range(32)]
m=b.data.meshes.new('Bore')
m.from_pydata(verts,[],faces)
o=b.data.objects.new('Bore',m)
s.collection.objects.link(o)
b.context.view_layer.objects.active=o
finish(black)
for poly in m.polygons[32:160]:
    for i in poly.loop_indices:m.color_attributes['Paint'].data[i].color=(*light,1)
for x in range(89,108,3):tube(x,0,0,9.4,1.4,steel,edge=.1)
for i in range(12):
    a=pi*i/6
    tube(114,8*cos(a),8*sin(a),.94,9,black,False,6,0)
barrel=export('SM_PhalanxSlide')
if '--preview' in __import__('sys').argv:
    mat=b.data.materials.new('Preview')
    mat.use_nodes=True
    nt=mat.node_tree
    v=nt.nodes.new('ShaderNodeVertexColor')
    v.layer_name='Paint'
    p=nt.nodes.get('Principled BSDF')
    nt.links.new(v.outputs[0],p.inputs[0])
    p.inputs['Metallic'].default_value=.52
    p.inputs['Roughness'].default_value=.38
    for mesh in [body,barrel]:mesh.data.materials.append(mat)
    barrel.location.y=16
    twin=barrel.copy()
    s.collection.objects.link(twin)
    twin.location.y=-16
    c=Vector((33,0,0))
    s.world=b.data.worlds.new('Studio')
    s.world.color=(.046,.065,.10)
    def point(o):
     o.rotation_euler=(c-o.location).to_track_quat('-Z','Y').to_euler()
    for pos,pwr in [((-120,-230,310),1900000),((280,-110,95),950000),((10,225,200),2000000)]:
     b.ops.object.light_add(type='AREA',location=c+Vector(pos))
     o=b.context.object
     point(o)
     o.data.energy=pwr
     o.data.size=170
    b.ops.object.camera_add(location=c+Vector((310,-245,171)))
    s.camera=b.context.object
    point(s.camera)
    s.camera.data.type='ORTHO'
    s.camera.data.ortho_scale=264
    s.camera.data.clip_end=3000
    s.render.engine='CYCLES'
    s.cycles.device='CPU'
    s.cycles.samples=6
    s.cycles.use_denoising=True
    s.render.resolution_x=960
    s.render.resolution_y=690
    s.render.resolution_percentage=100
    s.render.filepath='D:/SSW/Saved/OrionQA/PhalanxDetail.png'
    b.ops.render.render(write_still=True)
