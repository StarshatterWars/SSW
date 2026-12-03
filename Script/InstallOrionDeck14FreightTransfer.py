"""Fit a Deck 14 freight transfer within its existing shaft envelope."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
side = globals().get('FREIGHT_SIDE', -1)
assert side in (-1, 1)
name = 'Port' if side == -1 else 'Starboard'
folder = 'Orion Deck 14 freight transfer' if side == -1 else 'Orion Deck 14 starboard freight transfer'
stops={14:-5500.,13:-2034.1747139,12:-654.1747139,11:-234.1747139,
       10:185.8252861,9:1830.,8:2825.,7:3800.,6:5100.,5:7200.}
cube=unreal.load_asset('/Engine/BasicShapes/Cube')
steel=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
floor=unreal.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
assert cube and steel and floor
scene=actors.get_all_level_actors()
assert not any(str(a.get_folder_path())==folder for a in scene)

def spawn(cls,label,p,rotation=None):
    a=actors.spawn_actor_from_class(cls,unreal.Vector(*p),rotation or unreal.Rotator())
    a.set_actor_label(label)
    a.set_folder_path(unreal.Name(folder))
    return a


lift=spawn(unreal.OrionLiftActor,f'{name} freight lift',(11600,side*4400,stops[14]-5),
           unreal.Rotator(yaw=-side*90))
lift.set_actor_scale3d(unreal.Vector(3,3,1))
lift.set_editor_property('cabin_name',f'{name.upper()} FREIGHT LIFT')
lift.set_editor_property('travel_centimeters',stops[5]-stops[14])
lift.set_editor_property('speed_centimeters',480.)
authored=[]
for deck,height in stops.items():
    stop=unreal.OrionLiftStop()
    stop.set_editor_property('deck',deck)
    stop.set_editor_property('height',height-stops[14])
    authored.append(stop)
lift.set_editor_property('stops',authored)

def fit(part, xyz, scale, material):
    part.set_static_mesh(cube)
    part.set_material(0,material)
    part.set_relative_transform(unreal.Transform(location=unreal.Vector(*xyz),scale=unreal.Vector(*scale)),False,True)
    part.set_collision_profile_name('BlockAllDynamic')


travel=stops[5]-stops[14]
fit(lift.get_editor_property('platform'),(0,0,0),(3.96,3.88,.30),floor)
fit(lift.get_editor_property('lower_gate'),(200,0,138),(.10,3.4,2.55),steel)
fit(lift.get_editor_property('upper_gate'),(200,0,travel+138),(.10,3.4,2.55),steel)
fit(lift.get_editor_property('cabin_door_port'),(194,-87,135),(.055,1.75,2.42),steel)
fit(lift.get_editor_property('cabin_door_starboard'),(194,87,135),(.055,1.75,2.42),steel)

def box(label,p,dims,material):
    part=spawn(unreal.StaticMeshActor,label,p)
    part.set_actor_scale3d(unreal.Vector(*(d/100 for d in dims)))
    part.static_mesh_component.set_static_mesh(cube)
    part.static_mesh_component.set_material(0,material)
    part.static_mesh_component.set_collision_profile_name('BlockAll')

retired=set()
for a in scene:
    if str(a.get_folder_path())!='Orion accommodation infill' or a.get_actor_location().y*side<=0:
        continue
    label=a.get_actor_label()
    loc=a.get_actor_location()
    if label=='Freight lift closed landing gate':
        number=next((n for n,z in stops.items() if abs(loc.z-z-152)<1),None)
        if number is None:
            continue
        a.set_actor_enable_collision(False)
        a.set_editor_property('hidden',True)
        retired.add(number)
    elif label=='Freight platform at cargo deck':
        a.set_actor_enable_collision(False)
        a.set_editor_property('hidden',True)
assert retired==set(stops),retired

for number,z in stops.items():
    for x in (11058,12142):
        box(f'Freight lift Deck {number} jamb',(x,side*3804,z+159),(136,16,318),steel)
# The 14th-deck floor remains solid at the bottom stop.
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_{name.upper()}_FREIGHT_LIFT_14_TO_5_INSTALLED')
