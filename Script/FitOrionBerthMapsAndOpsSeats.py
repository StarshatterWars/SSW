"""Fit live system maps to the officer furnishings and link the Ops chairs."""
from math import atan2, degrees
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
folder = 'Orion berth maps and Ops seats'
# Measured from the desk and canopy screen polygons in the pack meshes.
desk_screens = [(unreal.Vector(56.48, 10.63, z), unreal.Vector(0, 1, 0),
                 unreal.Vector(0, 0, 1), 99.4, 54.4) for z in (121.58, 189.32)]
bed_screens = [(unreal.Vector(267.19, y, 205.98), unreal.Vector(.586, 0, .810),
                unreal.Vector(-.810, 0, .586), width, 27.2)
               for y, width in ((-91.06, 69.4), (-35.81, 34.9))]


def map_display(furniture, face, index):
    center, normal, up, width, height = face
    transform = furniture.get_actor_transform()
    face_point = unreal.MathLibrary.transform_location(transform, center)
    up_point = unreal.MathLibrary.transform_location(transform, center + up * height)
    across = unreal.MathLibrary.cross_vector_vector(normal, up)
    side_point = unreal.MathLibrary.transform_location(transform, center + across * width)
    up_world = up_point - face_point
    side_world = side_point - face_point
    normal_world = unreal.MathLibrary.cross_vector_vector(up_world, side_world)
    normal_world = normal_world / normal_world.length()
    rotation = unreal.MathLibrary.make_rot_from_xz(normal_world * -1, up_world)
    screen = actors.spawn_actor_from_class(unreal.OrionReadyRoomTerminal,
        face_point + normal_world * .45, rotation)
    screen.set_actor_label(f'{furniture.get_actor_label()} / System map {index}')
    screen.set_folder_path(unreal.Name(folder))
    screen.set_actor_scale3d(unreal.Vector(1, side_world.length() / (1440 * .21),
                                           up_world.length() / (810 * .21)))
    sector = index == 2 and 'Command stateroom' not in furniture.get_actor_label()
    screen.set_editor_property('screen', unreal.OrionReadyRoomScreen.REGION if sector
                               else unreal.OrionReadyRoomScreen.SYSTEM)
    screen.set_editor_property('display_only', True)
    screen.set_editor_property('display_range', 650.)


def fit_screens():
    scene = actors.get_all_level_actors()
    for actor in scene:
        if str(actor.get_folder_path()) == folder:
            assert actors.destroy_actor(actor)

    screens = 0
    for actor in scene:
        if not isinstance(actor, unreal.StaticMeshActor):
            continue
        location = str(actor.get_folder_path())
        apartment = location == 'Officer apartment'
        if not apartment and not location.startswith(('Orion officer bedrooms/',
                'Orion officer accommodation wings/Furnishings/', 'Orion officer allocation/',
                'Orion command staterooms/')):
            continue
        mesh = actor.static_mesh_component.static_mesh
        if not mesh:
            continue
        name = mesh.get_name()
        faces = desk_screens if name in ('SM_BedroomDeskV02', 'SM_BedroomDeskV03') else (
            bed_screens if name == 'SM_BedFrameV001' and not apartment else ())
        for index, face in enumerate(faces, 1):
            map_display(actor, face, index)
            screens += 1

    chairs = {actor.get_actor_label(): actor for actor in scene
              if isinstance(actor, unreal.StaticMeshActor)
              and actor.get_actor_label().endswith(' integrated chair')}
    seats = 0
    for terminal in scene:
        if not isinstance(terminal, unreal.OrionReadyRoomTerminal):
            continue
        label = terminal.get_actor_label()
        if not label.startswith('Ready room review / ') or not label.endswith(' interaction'):
            continue
        chair = chairs.get(label.removesuffix(' interaction') + ' integrated chair')
        if not chair:
            continue
        center, extent = chair.get_actor_bounds(False)
        delta = terminal.get_actor_location() - center
        delta.z = 0
        forward = delta / delta.length()
        point = center + forward * 30.33
        point.z = center.z - extent.z + 2
        yaw = degrees(atan2(forward.y, forward.x)) - 90
        seat = actors.spawn_actor_from_class(unreal.OrionSeatActor, point, unreal.Rotator(yaw=yaw))
        seat.set_actor_label(label.removesuffix(' interaction') + ' seat anchor')
        seat.set_folder_path(unreal.Name(folder))
        seat.set_editor_property('interaction_distance', 100.)
        if (not terminal.get_editor_property('display_only')
                and terminal.get_editor_property('screen') != unreal.OrionReadyRoomScreen.FOOTAGE):
            seat.set_editor_property('linked_terminal', terminal)
        seats += 1
    assert levels.save_current_level()
    unreal.log(f'ORION_BERTH_MAPS_AND_OPS_SEATS screens={screens} seats={seats}')
    return screens, seats


assert levels.load_level('/Game/ThirdPerson/Maps/OrionOfficerApartment')
assert fit_screens() == (2, 0)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
          if isinstance(actor, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
screens, seats = fit_screens()
assert screens == 372 and seats >= 6, (screens, seats)
export_layout(start)
data = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
terminals = data.get_editor_property('terminals')
assert sum(t.get_editor_property('display_range') > 0 for t in terminals) == screens
assert sum(len(t.get_editor_property('popup_seats')) for t in terminals) == 6
unreal.log('ORION_BERTH_MAPS_AND_OPS_SEATS_BAKED')
