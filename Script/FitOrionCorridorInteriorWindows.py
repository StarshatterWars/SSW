"""Fit editable interior windows into selected port and starboard frame walls."""
from pathlib import Path
import re
import sys
import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Script'))
from ExportOrionLaunchLayout import export_layout
from OrionCorridorInstances import instance

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene=actors.get_all_level_actors()
folder='Orion frame corridor windows'
assert not any(str(a.get_folder_path())==folder for a in scene)
cube=unreal.load_asset('/Engine/BasicShapes/Cube')
matte=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
trim=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
glass=unreal.load_asset('/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass')
assert all((cube,matte,trim,glass))

def block(name,x,y0,y1,z0,z1,mat,width=16,group=folder):
    a=actors.spawn_actor_from_class(unreal.StaticMeshActor,unreal.Vector(x,(y0+y1)/2,(z0+z1)/2))
    a.set_actor_label(name)
    a.set_folder_path(unreal.Name(group))
    a.set_actor_scale3d(unreal.Vector(width/100,(y1-y0)/100,(z1-z0)/100))
    c=a.static_mesh_component
    c.set_static_mesh(cube)
    c.set_material(0,mat)
    c.set_collision_profile_name('BlockAll')
    return a

targets={}
for a in scene:
    if a.get_editor_property('hidden') or not isinstance(a,unreal.StaticMeshActor):
        continue
    name=a.get_actor_label()
    group=str(a.get_folder_path())
    match=re.fullmatch(r'D(\d\d)-F(\d\d) transverse wall',name)
    c,e=a.get_actor_bounds(False)
    if match and group.startswith('Orion full transverse passages/Deck '):
        deck,frame=map(int,match.groups())
        if frame not in (3,7):
            continue
    elif (group=='Orion live Deck 11 crossovers' and name=='Connector wall' and
          abs(c.x-33148)<1):
        deck,frame=11,3
    else:
        continue
    side=-1 if c.y<0 else 1
    key=(deck,frame,side)
    if key not in targets or c.x>targets[key][1].x:
        targets[key]=(a,c,e)
assert len(targets)==28,sorted(targets)

for (deck,frame,side),(a,c,e) in sorted(targets.items()):
    y=side*1250
    x=c.x
    z=c.z-e.z
    lo,hi=y-120,y+120
    assert c.y-e.y<lo<hi<c.y+e.y
    group=str(a.get_folder_path())
    name=a.get_actor_label()
    for low,high in ((c.y-e.y,lo),(hi,c.y+e.y)):
        block(name,x,low,high,z,c.z+e.z,matte,2*e.x,group)
    if c.z+e.z>z+345.1:
        block('Window header closure',x,lo,hi,z+345,c.z+e.z,matte)
    assert actors.destroy_actor(a)
    parts={
        'Sill':block('Window sill',x,lo,hi,z+118,z+128,trim),
        'LowerWall':block('Window lower wall',x,lo,hi,z,z+118,matte),
        'UpperWall':block('Window upper wall',x,lo,hi,z+239,z+345,matte),
        'WindowHead':block('Window head',x,lo,hi,z+229,z+239,trim),
        'LeftJamb':block('Window left jamb',x,lo,lo+12,z+128,z+229,trim),
        'RightJamb':block('Window right jamb',x,hi-12,hi,z+128,z+229,trim),
        'WindowInfill':block('Window closed wall',x,lo+12,hi-12,z+128,z+229,matte),
        'WindowGlass':block('Window glazing',x,lo+12,hi-12,z+128,z+229,glass,5),
    }
    suffix='P' if side<0 else 'S'
    p=instance('BP_OrionCorridorInteriorWindow',f'D{deck:02d}-F{frame:02d}-{suffix} interior window',
               unreal.Vector(x,y,z),parts,False)
    p.set_editor_property('has_window',True)
    components=p.get_components_by_class(unreal.StaticMeshComponent)
    glazing,=(q for q in components if unreal.Name('OrionWindowGlass') in q.component_tags)
    infill,=(q for q in components if unreal.Name('OrionWindowInfill') in q.component_tags)
    assert glazing.is_visible() and not infill.is_visible(),p.get_actor_label()

assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_INTERIOR_FRAME_WINDOWS_BAKED {len(targets)}')
unreal.SystemLibrary.quit_editor()
