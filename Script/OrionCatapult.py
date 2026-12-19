"""Blender 4.1, centimetres, forward +X. Separate pivot at the launch bar trunnion."""
from pathlib import Path
import bpy as b, math, sys
from mathutils import Vector
out=Path(__file__).resolve().parents[1]/'ArtSource'/'Catapult'
out.mkdir(exist_ok=True)
b.ops.wm.read_factory_settings(use_empty=True)
scene=b.context.scene
scene.unit_settings.system='METRIC'
scene.unit_settings.scale_length=.01
def mat(n,c,metal=.6):
 m=b.data.materials.new(n)
 m.diffuse_color=(*c,1)
 m.use_nodes=True
 p=m.node_tree.nodes.get('Principled BSDF')
 p.inputs['Base Color'].default_value=m.diffuse_color
 p.inputs['Roughness'].default_value=.31
 p.inputs['Metallic'].default_value=metal
 if n=='Lens':
  p.inputs['Emission Color'].default_value=(.016,.34,1,1)
  p.inputs['Emission Strength'].default_value=4
 return m
steel=mat('Steel',(.4,.49,.57))
dark=mat('Graphite',(.028,.044,.065))
blue=mat('Band',(.042,.13,.29))
cyan=mat('Lens',(.02,.48,.96),0)
def start(name):
 global group
 group=b.data.collections.new('SM_Orion'+name)
 scene.collection.children.link(group)
def part(m,x,y,z,l,w,h,r=.35,angle=0):
 b.ops.mesh.primitive_cube_add(size=1,location=(x,y,z))
 ob=b.context.object
 ob.dimensions=(l,w,h)
 b.ops.object.transform_apply(location=False,rotation=False,scale=True)
 ob.rotation_euler.z=angle
 ob.data.materials.append(m)
 for c in list(ob.users_collection): c.objects.unlink(ob)
 group.objects.link(ob)
 if r:
  mod=ob.modifiers.new('Edge','BEVEL')
  mod.width=min(r,min(l,w,h)*.4)
  mod.segments=1
 return ob
def export():
 b.ops.object.select_all(action='DESELECT')
 for o in group.objects:o.select_set(True)
 b.context.view_layer.objects.active=group.objects[0]
 b.ops.object.convert(target='MESH')
 b.ops.object.join()
 o=b.context.object
 o.name=o.data.name=group.name
 b.ops.object.origin_set(type='ORIGIN_CURSOR')
 b.ops.object.mode_set(mode='EDIT')
 b.ops.mesh.select_all(action='SELECT')
 b.ops.mesh.quads_convert_to_tris()
 b.ops.uv.smart_project(island_margin=.004)
 b.ops.object.mode_set(mode='OBJECT')
 assert not o.data.validate()
 print('LAUNCH',o.name,tuple(o.dimensions),len(o.data.polygons),flush=True)
 b.ops.export_scene.fbx(filepath=str(out/(o.name+'.fbx')),use_selection=True,object_types={'MESH'},apply_unit_scale=True,axis_forward='-Y',axis_up='Z',bake_anim=False,mesh_smooth_type='FACE')
 return o
start('Catapult')
part(dark,4180,0,.65,8840,78,1.3)
for s in [-1,1]:
 part(steel,4180,13*s,1.7,8840,10,.9)
 part(blue,4180,29*s,1.45,8840,20,.55)
 for i in range(34):
  x=-240+260*i
  part(steel,x+129.9,22*s,1.85,259.6,5,.55)
  part(dark,x+129,31*s,1.8,251,9,.4)
  part(cyan,x+62,31*s,2.04,95,3,.32)
  for j in range(3):part(steel,x+177+j*15,31*s,2.1,6,7,.4,.1,s*.3)
rail=export()
start('Greyhound')
part(dark,0,0,3.6,113,43,2.8,1)
part(steel,0,0,5.6,106,40,2.2)
part(blue,12,0,7.4,69,35,2.1)
for s in [-1,1]:
 part(steel,-8,s*14,11,52,8,9,2)
 part(dark,-15,s*14,15.7,30,5,1)
 part(steel,11,s*14,18.5,13,8,7,1.2)
 part(cyan,33,s*9,8.8,19,5,1)
 for i in range(4):part(dark,-46+i*4,s*9,7,1.6,11,.8)
shuttle=export()
start('LaunchBar')
part(steel,46,0,0,92,8,7,1)
part(dark,45,0,3.7,67,4,1)
part(steel,92,0,0,7,27,7,1.4)
for s in [-1,1]:
 part(blue,9,6*s,0,30,5,9)
 part(steel,0,8*s,0,12,3,12,2)
bar=export()
start('DeckLens')
part(dark,0,0,.9,80,28,1.8)
part(steel,0,0,2.1,78,26,1.3)
part(dark,0,0,3,69,19,1)
for i in range(-2,3):part(cyan,i*13,0,3.7,11,15,1)
for x in [-36,36]:
 for y in [-9,9]:part(dark,x,y,2.9,3,3,.6)
lamp=export()
bar.location=(-80,0,60)
bar.rotation_euler.y=math.atan2(45,80)
lamp.location=(28,-66,0)
scene.render.engine='CYCLES'
scene.cycles.samples=6
scene.render.threads_mode='FIXED'
scene.render.threads=3
scene.render.resolution_x=960
scene.render.resolution_y=540
scene.render.resolution_percentage=100
scene.world=b.data.worlds.new('Hangar')
scene.world.color=(.36,.41,.52)
for loc in [(150,-120,320),(-160,50,160)]:
 b.ops.object.light_add(type='AREA',location=loc)
 a=b.context.object
 a.data.energy=1100000
 a.data.shape='DISK'
 a.data.size=220
 a.rotation_euler=(-a.location).to_track_quat('-Z','Y').to_euler()
b.ops.object.camera_add()
scene.camera=cam=b.context.object
cam.data.type='ORTHO'
cam.data.clip_end=20000
for n,loc,target,d in [('Assembly',(193,-297,198),(-7,-12,20),301),('FloorLamp',(48,-139,64),lamp.location,104)]:
 cam.location=loc
 cam.data.ortho_scale=d
 cam.rotation_euler=(Vector(target)-cam.location).to_track_quat('-Z','Y').to_euler()
 scene.render.filepath=str(out/(n+'.png'))
 b.ops.render.render(write_still=True)
b.ops.wm.save_as_mainfile(filepath=str(out/'OrionCatapult.blend'))
