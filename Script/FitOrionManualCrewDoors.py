"""Finish interaction on the officer doors that predate the shared junior Blueprint."""
from pathlib import Path
import re
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
wardrobes = {a.get_actor_label(): a for a in scene if isinstance(a, unreal.StaticMeshActor)
             and a.static_mesh_component.static_mesh
             and a.static_mesh_component.static_mesh.get_name() == 'SM_BedroomCloset'}


def replace(source, label, mesh, hinge, swing, leaf_transform, barrier):
    door = actors.spawn_actor_from_class(unreal.OrionCabinetDoorActor, hinge)
    assert door, label
    door.set_actor_label(label)
    door.set_folder_path(unreal.Name('Orion interactive officer doors'))
    door.set_editor_property('swing_degrees', swing)
    door.set_editor_property('closed_collision_extent', barrier)
    leaf = door.get_editor_property('leaf')
    leaf.set_static_mesh(mesh)
    leaf.set_relative_transform(leaf_transform, False, True)
    assert actors.destroy_actor(source)


wardrobe_count = head_count = 0
for actor in scene:
    label = actor.get_actor_label()
    if (isinstance(actor, unreal.StaticMeshActor) and label.endswith(' / ClosetDoor')
            and label.removesuffix('Door') in wardrobes):
        panel = actor.static_mesh_component
        mesh = panel.static_mesh
        if not mesh or mesh.get_name() != 'SM_BedroomClosetDoor_V02':
            continue
        center, extent = actor.get_actor_bounds(False)
        cabinet, _ = wardrobes[label.removesuffix('Door')].get_actor_bounds(False)
        span = unreal.Vector(extent.x, 0, 0) if extent.x > extent.y else unreal.Vector(0, extent.y, 0)
        hinge = center + span
        offset = center - cabinet
        swing = 95 if offset.y * span.x - offset.x * span.y < 0 else -95
        transform = unreal.MathLibrary.make_relative_transform(panel.get_world_transform(),
                                                               unreal.Transform(location=hinge))
        replace(actor, label + ' / native hinge', mesh, hinge, swing, transform, unreal.Vector())
        wardrobe_count += 1
    elif isinstance(actor, unreal.PersonnelSlidingDoor):
        match = re.fullmatch(r'Officer cabin (\d+) head automatic door', label)
        if not match:
            continue
        center = actor.get_actor_location()
        mesh = actor.get_editor_property('leaf_mesh').static_mesh
        bounds = mesh.get_bounds()
        half_width = 63.
        half_height = 105.
        half_depth = 4.
        hinge = center - unreal.Vector(half_width, 0, 0)
        rotation = unreal.Rotator(yaw=90)
        scale = unreal.Vector(half_depth / bounds.box_extent.x, half_width / bounds.box_extent.y,
                              half_height / bounds.box_extent.z)
        orientation = unreal.Transform(rotation=rotation, scale=scale)
        transform = unreal.Transform(location=center - hinge - orientation.transform_location(bounds.origin),
                                     rotation=rotation, scale=scale)
        swing = 92. if int(match[1]) % 2 else -92.
        replace(actor, label.replace('automatic', 'manual'), mesh, hinge, swing, transform,
                unreal.Vector(half_width, half_depth, half_height))
        head_count += 1

assert wardrobe_count in (0, 21) and head_count in (0, 72), (wardrobe_count, head_count)
doors = [a for a in actors.get_all_level_actors() if isinstance(a, unreal.OrionCabinetDoorActor)]
assert sum(a.get_actor_label().endswith(' / native hinge') for a in doors) == 93
assert sum(a.get_actor_label().endswith(' head manual door') for a in doors) == 72
common_stalls = sum(len(a.get_editor_property('interior_doors')) for a in actors.get_all_level_actors()
                    if str(a.get_folder_path()) == 'Orion reusable communal heads')
assert sum(a.get_actor_label().startswith('Crew head / Fenris privacy door ') for a in doors) + common_stalls == 113
assert levels.save_current_level()
export_layout(start)
layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
assert len(layout.get_editor_property('cabinet_doors')) == len(doors)
unreal.log(f'ORION_MANUAL_CREW_DOORS_VERIFIED layouts={len(doors)} wardrobes=93 heads=72 stalls=113')
