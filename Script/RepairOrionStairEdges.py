"""Close the three dorsal stair cores at tread and turn-landing edges."""
from pathlib import Path
import re
import sys
import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Script'))
from ExportOrionLaunchLayout import export_layout

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
folder='Orion dorsal stair edge repairs'
cube=assets.load_asset('/Engine/BasicShapes/Cube')
matte=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
assert cube and matte
scene=actors.get_all_level_actors()
for actor in scene:
    if str(actor.get_folder_path())==folder:
        assert actors.destroy_actor(actor)

def seal(label,a,b,c,d,lo,hi):
    assert a<b and c<d and lo<hi
    actor=actors.spawn_actor_from_class(unreal.StaticMeshActor,unreal.Vector((a+b)/2,(c+d)/2,(lo+hi)/2))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    actor.set_actor_scale3d(unreal.Vector((b-a)/100,(d-c)/100,(hi-lo)/100))
    component=actor.static_mesh_component
    component.set_static_mesh(cube)
    component.set_material(0,matte)
    component.set_collision_profile_name('BlockAll')

stairs=0
landings=0
labels=0
for actor in scene:
    label=actor.get_actor_label()
    c,e=actor.get_actor_bounds(False)
    if isinstance(actor,unreal.TextRenderActor):
        component=actor.get_component_by_class(unreal.TextRenderComponent)
        old=str(component.get_editor_property('text'))
        new=old
        if -38700<c.x<-36700 and 16600<c.z<17000:
            if old=='3':
                new='2'
            elif 'DECK 3' in old:
                new=old.replace('DECK 3','DECK 2')
        central={'CENTRAL CORE  126 M':'SERVICE LANDING  /  UP TO DECK 2',
                 'CENTRAL CORE  146 M':'UPPER SERVICE LANDING  /  UP TO DECK 2',
                 'CENTRAL CORE  165.6 M':'DECK 2  /  DORSAL CONNECTOR'}
        if old in central:
            new=central[old]
        if new!=old:
            component.set_text(new)
            labels+=1
    if str(actor.get_folder_path())!='Orion central core' or not isinstance(actor,unreal.StaticMeshActor):
        continue
    if re.fullmatch(r'(Central core|Aft observatory core|Forward bridge core) stair tread',label):
        # The original treads leave a narrow slot against the outside
        # shaft lining. Fill only that slot, with the top below the nosing.
        side=1 if c.y>0 else -1
        edge=abs(c.y)+e.y
        if not 278<edge<290:
            continue
        low,high=sorted((side*(edge-.5),side*289.9))
        top=c.z+e.z-.35
        seal('Stair nosing edge infill',c.x-e.x,c.x+e.x,low,high,top-10,top)
        stairs+=1
    elif re.fullmatch(r'(Aft observatory core|Forward bridge core) landing',label):
        # Deck arrivals open laterally onto the corridor. Only intermediate
        # switchback landings need full-height side guards.
        top=c.z+e.z
        served=(14410,16560,17360,18100,19700,20450)
        if min(abs(top-z) for z in served)<2:
            continue
        for side in (-1,1):
            low,high=sorted((side*279,side*290))
            seal('Intermediate stair landing edge guard',c.x-e.x,c.x+e.x,low,high,top-1,top+110)
        landings+=1

assert stairs>600 and landings>0,(stairs,landings,labels)
assert levels.save_current_level()
unreal.log(f'ORION_STAIR_EDGES_REPAIRED treads={stairs} landings={landings} signs={labels}')
export_layout(start,include_review_signs=True)
unreal.log('ORION_STAIR_REPAIRS_BAKED')
