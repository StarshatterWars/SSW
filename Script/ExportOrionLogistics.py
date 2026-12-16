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
 settings={}
 def material(m):
  import hashlib,json
  assert m
  n=next((node for node in m.node_tree.nodes if node.type=='BSDF_PRINCIPLED'),None) if m.use_nodes else None
  assert not n or not n.inputs['Base Color'].is_linked
  rgb=n.inputs['Base Color'].default_value[:3] if n else m.diffuse_color[:3]
  pbr=[round(v,7) for v in (*rgb,n.inputs['Metallic'].default_value if n else m.metallic,n.inputs['Roughness'].default_value if n else m.roughness)]
  key='Fab_'+hashlib.sha256(json.dumps(pbr).encode()).hexdigest()[:12]
  if key not in mats:
   mat=bpy.data.materials.new(key)
   mat.diffuse_color=(*rgb,1)
   mat.metallic=pbr[3]
   mat.roughness=pbr[4]
   mats[key]=mat
   settings[key]=pbr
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
 import json
 (out/(name+'.json')).write_text(json.dumps({m.name:settings[m.name] for m in o.data.materials},indent=2)+'\n',encoding='utf8')
