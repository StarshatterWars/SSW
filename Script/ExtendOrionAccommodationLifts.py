"""Give both Orion accommodation shafts a continuous route from Deck 12 to 10."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
shaft_folder = 'Orion accommodations lifts'
lifts = [a for a in scene if str(a.get_folder_path()) == shaft_folder
         and isinstance(a, unreal.OrionIslandElevator)]
assert len(lifts) == 2


def copy_part(source, height_delta):
    point = source.get_actor_location()
    point.z += height_delta
    part = actors.spawn_actor_from_class(unreal.StaticMeshActor, point, source.get_actor_rotation())
    part.set_actor_label(source.get_actor_label())
    part.set_folder_path(unreal.Name(shaft_folder))
    part.set_actor_scale3d(source.get_actor_scale3d())
    part.static_mesh_component.set_static_mesh(source.static_mesh_component.static_mesh)
    part.static_mesh_component.set_material(0, source.static_mesh_component.get_material(0))
    part.static_mesh_component.set_collision_profile_name('BlockAll')


for lift in lifts:
    if lift.get_editor_property('travel_centimeters') == 840.:
        continue
    assert lift.get_editor_property('travel_centimeters') == 420.
    point = lift.get_actor_location()
    port = point.y < 0
    side = -1 if port else 1
    missing_deck = -654.1747139 if port else 185.8252861
    delta = side * 420.
    opening_wall, = (a for a in scene if a.get_actor_label() == 'Outer corridor bulkhead'
                     and a.get_actor_location().y * side > 1000
                     and abs(a.get_actor_location().z - missing_deck - 180) < 2)
    wall_location = opening_wall.get_actor_location()
    wall_location.y = side * 3662.
    wall_scale = opening_wall.get_actor_scale3d()
    wall_scale.y = 54.76
    assert opening_wall.set_actor_location(wall_location, False, False)
    opening_wall.set_actor_scale3d(wall_scale)

    for part in scene:
        if not isinstance(part, unreal.StaticMeshActor) or str(part.get_folder_path()) != shaft_folder:
            continue
        label = part.get_actor_label()
        loc = part.get_actor_location()
        if loc.y * side <= 0:
            continue
        if label.endswith((' near jamb', ' lintel', ' threshold')):
            offset = 180. if label.endswith(' near jamb') else 315. if label.endswith(' lintel') else -10.
            if abs(loc.z - (missing_deck - delta + offset)) < 2:
                copy_part(part, delta)
        elif label.endswith((' rear shaft wall', ' shaft side', ' door pocket')):
            loc.z += delta / 2
            scale = part.get_actor_scale3d()
            scale.z += 4.2
            assert part.set_actor_location(loc, False, False)
            part.set_actor_scale3d(scale)
        elif label.endswith(' shaft base' if port else ' shaft ceiling'):
            loc.z += delta
            assert part.set_actor_location(loc, False, False)
    if port:
        point.z -= 420.
        assert lift.set_actor_location(point, False, True)
    upper = lift.get_editor_property('upper_gate')
    gate_location = upper.get_editor_property('relative_location')
    gate_location.z += 420.
    upper.set_relative_location(gate_location, False, True)
    lift.set_editor_property('travel_centimeters', 840.)
    lift.set_actor_label(('Port' if port else 'Starboard') + ' accommodation lift')

for lift in lifts:
    if isinstance(lift, unreal.OrionLiftActor):
        continue
    name = lift.get_actor_label()
    target = actors.spawn_actor_from_class(unreal.OrionLiftActor, lift.get_actor_location(),
                                           lift.get_actor_rotation())
    target.set_actor_label(name)
    target.set_folder_path(unreal.Name(shaft_folder))
    for field in ('travel_centimeters', 'speed_centimeters'):
        target.set_editor_property(field, lift.get_editor_property(field))
    stops = []
    for deck, height in ((12, 0.), (11, 420.), (10, 840.)):
        stop = unreal.OrionLiftStop()
        stop.set_editor_property('deck', deck)
        stop.set_editor_property('height', height)
        stops.append(stop)
    target.set_editor_property('stops', stops)
    target.set_editor_property('cabin_name', name.upper())
    for name in ('platform', 'lower_gate', 'upper_gate', 'cabin_door_port', 'cabin_door_starboard'):
        source = lift.get_editor_property(name)
        component = target.get_editor_property(name)
        component.set_static_mesh(source.static_mesh)
        component.set_material(0, source.get_material(0))
        component.set_relative_transform(unreal.MathLibrary.make_relative_transform(
            source.get_world_transform(), lift.get_actor_transform()), False, True)
        component.set_collision_profile_name(source.get_collision_profile_name())
    keep = unreal.AttachmentRule.KEEP_WORLD
    for part in lift.get_attached_actors():
        part.attach_to_component(target.get_editor_property('platform'), '', keep, keep, keep, False)
    assert actors.destroy_actor(lift)

assert levels.save_current_level()
export_layout(start)
layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
routes = [tuple(stop.get_editor_property('deck') for stop in placement.get_editor_property('stops'))
          for placement in layout.get_editor_property('personnel_lifts')]
assert routes.count((12, 11, 10)) == 2, routes
unreal.log('ORION_BOTH_LIFTS_SERVE_DECKS_10_12')
