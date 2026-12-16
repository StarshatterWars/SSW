"""Blender 4.1 background export of local Fab deck vehicles and cargo. Source units are metres."""
import bpy,os,math
from pathlib import Path
from mathutils import Vector
base=Path(os.environ["LOCALAPPDATA"])/'com.epicgames.eglv2/FabLibrary'
for path in base.glob('Sci Fi */fbx/*.fbx'):
 if path.stem.lower() not in ('aircraft_tug_truck','supply_crate','missile_crate_01'):continue
 if os.getenv('ORION_FBX') and os.getenv('ORION_FBX')!=path.stem:continue
 bpy.ops.wm.read_factory_settings(use_empty=True)
 bpy.ops.import_scene.fbx(filepath=str(path))
 obs=[o for o in bpy.context.scene.objects if o.type=='MESH']
 pts=[o.matrix_world@Vector(v) for o in obs for v in o.bound_box]
 lo,hi=[Vector(f(v[i] for v in pts) for i in range(3)) for f in (min,max)]
 import bmesh
 is_tug='tug' in path.stem.lower()
 name='SM_Orion'+('AircraftTug' if is_tug else 'MissileCrate' if 'missile' in path.stem.lower() else 'SupplyCrate')
 out=Path(bpy.path.abspath(os.getcwd()))/'ArtSource/GameFBX/OrionEquipment/Logistics'
 out.mkdir(exist_ok=True,parents=True)
 mats={}
 def material(m):
  r,g,b=(m.diffuse_color[:3] if m else (.3,.3,.3))
  if r>g*1.4 and r>b*1.4:key='Amber'
  elif g>r*1.4 or b>r*1.4:key='Blue'
  elif r<.15:key='Rubber'
  elif r<.32:key='Gunmetal'
  elif r>.68:key='Steel'
  else:key='Titanium'
  if key not in mats:
   mats[key]=bpy.data.materials.new('Logistics'+key)
   mats[key].diffuse_color=dict(Amber=(.85,.32,.025,1.),Blue=(.05,.19,.32,1.),Rubber=(.032,.04,.05,1.),Gunmetal=(.1,.145,.18,1.),Steel=(.58,.64,.69,1.),Titanium=(.27,.36,.45,1.))[key]
  return mats[key]
 bpy.ops.object.select_all(action='DESELECT')
 for o in obs:
  o.select_set(True)
  for slot in o.material_slots:
   if slot.material not in mats.values():slot.material=material(slot.material)
 bpy.context.view_layer.objects.active=max(obs,key=lambda o:len(o.data.polygons))
 bpy.ops.object.make_single_user(type='SELECTED_OBJECTS',object=True,obdata=True)
 bpy.ops.object.parent_clear(type='CLEAR_KEEP_TRANSFORM')
 bpy.ops.object.join()
 o=bpy.context.object
 bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
 o.name=o.data.name=name
 bpy.ops.object.material_slot_remove_unused()
 bm=bmesh.new();bm.from_mesh(o.data)
 bmesh.ops.remove_doubles(bm,verts=list(bm.verts),dist=0.00008)
 bm.to_mesh(o.data);bm.free()
 print('WELDED',name,len(o.data.loop_triangles),flush=True)
 mod=o.modifiers.new('Deck detail','DECIMATE')
 mod.ratio=min(1,(120000 if is_tug else 48000)/len(o.data.loop_triangles))
 mod.use_collapse_triangulate=True
 bpy.ops.object.modifier_apply(modifier=mod.name)
 bpy.context.view_layer.update()
 o.location=Vector((-(o.bound_box[0][0]+o.bound_box[6][0])*.5,-(o.bound_box[0][1]+o.bound_box[6][1])*.5,-o.bound_box[0][2]))
 bpy.ops.object.transform_apply(location=True,rotation=False,scale=False)
 if not o.data.uv_layers:
  bpy.ops.object.mode_set(mode='EDIT')
  bpy.ops.mesh.select_all(action='SELECT')
  bpy.ops.uv.cube_project(cube_size=1.,scale_to_bounds=False)
  bpy.ops.object.mode_set(mode='OBJECT')
 bpy.ops.export_scene.fbx(filepath=str(out/(name+'.fbx')),use_selection=True,object_types={'MESH'},axis_forward='-Y',axis_up='Z',apply_unit_scale=True,mesh_smooth_type='FACE',bake_anim=False)
 print('EXPORTED',name,o.dimensions,len(o.data.loop_triangles),[m.name for m in o.data.materials],flush=True)
