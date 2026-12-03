"""Restore both Orion accommodation lift stops at Deck 11."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
          if isinstance(actor, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
folder = 'Orion Deck 11 accommodation lift landings'
lift_folder = 'Orion accommodations lifts'
entrance_folder = 'Orion Deck 11 straight entrance'
z = -234.1747139
left, right = 63100., 63582.
scene = actors.get_all_level_actors()
cube = unreal.load_asset('/Engine/BasicShapes/Cube')
deck = unreal.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
wall = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
assert cube and deck and wall


def block(label, a, b, c, d, lo, hi, material, target=folder, collision=True):
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,
                unreal.Vector((a+b)/2, (c+d)/2, (lo+hi)/2))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(target))
    actor.set_actor_scale3d(unreal.Vector((b-a)/100, (d-c)/100, (hi-lo)/100))
    component = actor.static_mesh_component
    component.set_static_mesh(cube)
    component.set_material(0, material)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')


lifts = [actor for actor in scene if isinstance(actor, unreal.OrionLiftActor)
         and str(actor.get_folder_path()) == lift_folder]
assert len(lifts) == 2
for lift in lifts:
    stops = list(lift.get_editor_property('stops'))
    numbers = [stop.get_editor_property('deck') for stop in stops]
    assert numbers in ([12, 10], [12, 11, 10]), numbers
    if numbers == [12, 10]:
        stop = unreal.OrionLiftStop()
        stop.set_editor_property('deck', 11)
        stop.set_editor_property('height', sum(item.get_editor_property('height') for item in stops)/2)
        stops.insert(1, stop)
        lift.set_editor_property('stops', stops)

for actor in scene:
    current_folder = str(actor.get_folder_path())
    if current_folder == folder:
        assert actors.destroy_actor(actor)
        continue
    label = actor.get_actor_label()
    entrance_wall = (current_folder == entrance_folder and
                     label in ('Deck 11 matte corridor wall','Deck 11 red stripe'))
    old_wall = (current_folder == 'Orion vertical bridge lift' and
                label == 'Original crew connector solid wall')
    if not (entrance_wall or old_wall):
        continue
    center, extent = actor.get_actor_bounds(False)
    lo, hi = center.x-extent.x, center.x+extent.x
    if hi <= left+.05 or lo >= right-.05 or abs(center.z-z-178)>90:
        continue
    material = actor.static_mesh_component.get_material(0)
    for a,b in ((lo,left),(right,hi)):
        if b-a > .05:
            block(label,a,b,center.y-extent.y,center.y+extent.y,
                  center.z-extent.z,center.z+extent.z,material,current_folder,label.endswith('wall'))
    assert actors.destroy_actor(actor)

for lift in lifts:
    side = -1 if lift.get_actor_location().y < 0 else 1
    inner, outer = sorted((side*300.,side*924.))
    jamb_a,jamb_b = sorted((side*300.,side*316.))
    block('Lift lobby deck',left,right,inner,outer,z-24,z,deck)
    block('Lift lobby header',left,right,jamb_a,jamb_b,z+265,z+350,wall)
    block('Lift lobby deckhead',left,right,inner,outer,z+350,z+368,wall)
    block('Lift lobby aft wall',left-16,left,inner,outer,z,z+350,wall)
    block('Lift lobby fore wall',right,right+16,*sorted((side*300.,side*576.)),z,z+350,wall)
    block('Lift lobby end wall',right,right+16,*sorted((side*924.,side*940.)),z,z+350,wall)
    block('Lift lobby outboard wall',left,right,*sorted((side*924.,side*940.)),z,z+350,wall)
    y = lift.get_actor_location().y
    block('Lift lobby threshold',right,63620,y-174,y+174,z-20,z,deck)

assert levels.save_current_level()
export_layout(start)
layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
routes = [tuple(stop.get_editor_property('deck') for stop in placement.get_editor_property('stops'))
          for placement in layout.get_editor_property('personnel_lifts')]
assert routes.count((12, 11, 10)) == 2, routes
unreal.log('ORION_ACCOMMODATION_DECK11_RESTORED')
