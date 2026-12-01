"""Fit standard personnel door trims and face chairs toward their work surfaces."""
from math import atan2, degrees, hypot
from pathlib import Path
from statistics import median
import re
import unreal

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
folder='Orion fitted frames and seating'
cube=assets.load_asset('/Engine/BasicShapes/Cube')
matte=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
assert cube and matte
edit=unreal.MaterialEditingLibrary
roughness=edit.get_material_property_input_node(matte,unreal.MaterialProperty.MP_ROUGHNESS)
assert isinstance(roughness,unreal.MaterialExpressionConstant)
if abs(roughness.get_editor_property('r')-.92)>.005:
    roughness.set_editor_property('r',.92)
    edit.recompile_material(matte)
    assert assets.save_loaded_asset(matte,False)
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path())==folder:
        assert actors.destroy_actor(actor)
scene=actors.get_all_level_actors()

def trim(door,name,along,up,size,collision=True):
    yaw=door.get_actor_rotation().yaw
    p=door.get_actor_location()+door.get_actor_forward_vector()*along+unreal.Vector(0,0,up)
    a=actors.spawn_actor_from_class(unreal.StaticMeshActor,p,unreal.Rotator(yaw=yaw))
    a.set_actor_label(name)
    a.set_folder_path(unreal.Name(folder))
    a.set_actor_scale3d(unreal.Vector(*(v/100 for v in size)))
    comp=a.get_component_by_class(unreal.StaticMeshComponent)
    comp.set_static_mesh(cube)
    comp.set_material(0,matte)
    comp.set_collision_profile_name('BlockAll' if collision else 'NoCollision')

door_count=0
for door in scene:
    if not isinstance(door, unreal.PersonnelSlidingDoor):
        continue
    label=door.get_actor_label()
    if label.endswith('automatic crew bulkhead'):
        # The crew bulkheads already have a 178 cm rough opening.
        trim(door,'Crew door head trim',0,108.5,(178,23,7),False)
        for side in (-1,1):
            trim(door,'Crew door jamb trim',side*89,0,(5,24,210),False)
    else:
        trim(door,'Personnel door head return',0,124,(242,31,38))
        for side in (-1,1):
            trim(door,'Personnel door jamb return',side*104.5,0,(35,31,210))
    door_count+=1

cache={}
def local_facing(mesh):
    key=mesh.get_path_name()
    if key in cache:
        return cache[key]
    test=Path(unreal.Paths.project_saved_dir())/'Automation'/'ChairFacing'
    test.mkdir(parents=True,exist_ok=True)
    task=unreal.AssetExportTask()
    task.object=mesh
    task.exporter=unreal.StaticMeshExporterFBX()
    task.filename=str(test/(mesh.get_name()+'.fbx'))
    options=unreal.FbxExportOption()
    options.set_editor_property('ascii',True)
    options.set_editor_property('level_of_detail',False)
    options.set_editor_property('collision',False)
    task.options=options
    task.automated=True
    task.prompt=False
    task.replace_identical=True
    assert unreal.Exporter.run_asset_export_task(task),key
    raw=Path(task.filename).read_text(encoding='utf-8-sig')
    match=re.search(r'Vertices: \*\d+ \{\s*a: (.*?)\}',raw,re.S)
    if not match:
        cache[key]=None
        return None
    values=[float(v) for v in re.split(r'[,\s]+',match.group(1).strip()) if v]
    points=list(zip(values[::3],values[1::3],values[2::3]))
    xs,ys,zs=zip(*points)
    threshold=max(zs)-.22*(max(zs)-min(zs))
    top=[(x,y) for x,y,z in points if z>=threshold]
    dx=(max(xs)+min(xs))/2-median(t[0] for t in top)
    dy=median(t[1] for t in top)-(max(ys)+min(ys))/2
    cache[key]=degrees(atan2(dy,dx)) if hypot(dx,dy)>4 else None
    return cache[key]

work=[]
seats=[]
for actor in scene:
    if not isinstance(actor,unreal.StaticMeshActor) or actor.get_editor_property('hidden'):
        continue
    label=actor.get_actor_label().lower()
    comp=actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh=comp.get_editor_property('static_mesh')
    if not mesh:
        continue
    center,extent=actor.get_actor_bounds(False)
    if 'chair' in label and 'inward-facing' not in label:
        seats.append((actor,mesh,center,extent))
    elif re.search(r'\b(table|worktable|desk|workstation|office console)\b',label) and 18<extent.z<90 and max(extent.x,extent.y)>42:
        work.append((center,extent))

aligned=0
for actor,mesh,p,e in seats:
    choices=[q for q,f in work if abs(p.z-e.z-q.z+f.z)<30 and
             45<hypot(q.x-p.x,q.y-p.y)<260]
    if not choices:
        continue
    angle=local_facing(mesh)
    if angle is None:
        continue
    q=min(choices,key=lambda v:hypot(v.x-p.x,v.y-p.y))
    actor.set_actor_rotation(unreal.Rotator(yaw=degrees(atan2(q.y-p.y,q.x-p.x))-angle),True)
    center,_=actor.get_actor_bounds(False)
    actor.add_actor_world_offset(unreal.Vector(p.x-center.x,p.y-center.y,0),False,True)
    aligned+=1

assert door_count and aligned
assert levels.save_current_level()
unreal.log(f'ORION_FRAMES_AND_SEATING_SAVED doors={door_count} chairs={aligned}')
