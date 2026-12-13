"""Fit the eight marked Deck 14 parking spots and bake them into live Orion."""
import json
from pathlib import Path
import re
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')

folder = 'Orion Deck 14 parked aircraft'
mesh_names = {
    'Falcon': 'Falcon/Falcon',
    'Stormhawk': 'Stormhawk/Storm',
    'Thunderbolt': 'Thunderbolt/Thunderbolt',
    'Zodiac': 'Zodiac/SM_Zodiac',
}
roster_file = Path(unreal.Paths.project_content_dir()) / 'GameData/Ships/orion_pilot_roster.json'
roster = json.loads(roster_file.read_text(encoding='utf-8'))['pilots']
squadron_by_fighter = {pilot['fighter']: pilot['squadron'] for pilot in roster}
order = ('Falcon', 'Stormhawk', 'Thunderbolt', 'Zodiac')
scene = actors.get_all_level_actors()
spots = []
for actor in scene:
    match = re.fullmatch(r'(Port|Starboard) parking outline ([1-4])', actor.get_actor_label())
    if match:
        spots.append((match[1], int(match[2]), actor.get_actor_location()))
assert len({(side, index) for side, index, _ in spots}) == len(spots) == 8, spots
meshes = {fighter: assets.load_asset('/Game/Models/' + path) for fighter, path in mesh_names.items()}
assert all(isinstance(mesh, unreal.StaticMesh) for mesh in meshes.values()), meshes
for actor in scene:
    if str(actor.get_folder_path()) == folder:
        assert actors.destroy_actor(actor)

for side, index, center in sorted(spots, key=lambda spot: (spot[0], spot[1])):
    fighter = order[index - 1]
    mesh = meshes[fighter]
    bounds = mesh.get_bounds()
    extent = bounds.box_extent
    assert min(extent.x, extent.y, extent.z) > 0, fighter
    if fighter == 'Falcon':
        scale = unreal.Vector(1200 / extent.x, 900 / extent.y, 225 / extent.z)
    else:
        uniform = min(1600 / extent.x, 1500 / extent.y)
        scale = unreal.Vector(uniform, uniform, uniform)
    origin = bounds.origin
    rotation = unreal.Rotator(yaw=180 if side == 'Starboard' else 0)
    offset = unreal.MathLibrary.rotate_angle_axis(
        unreal.Vector(origin.x * scale.x, origin.y * scale.y, 0),
        rotation.yaw, unreal.Vector(0, 0, 1))
    location = center - offset
    location.z += (extent.z - origin.z) * scale.z
    parked = actors.spawn_actor_from_class(unreal.StaticMeshActor, location, rotation)
    assert parked, fighter
    parked.set_actor_label(f'{side} D14-{index:02d} / {squadron_by_fighter[fighter]} / {fighter}')
    parked.set_folder_path(unreal.Name(folder))
    parked.set_actor_scale3d(scale)
    mesh_component = parked.static_mesh_component
    mesh_component.set_static_mesh(mesh)
    mesh_component.set_collision_profile_name('BlockAll')
    actual_center, actual_extent = parked.get_actor_bounds(False)
    assert abs(actual_center.z - actual_extent.z - center.z) < 1.0, fighter
    assert actual_extent.x < 2000 and actual_extent.y < 1900, fighter
    unreal.log(f'ORION_PARKED {side} {index} {fighter} {location}')

start, = [a.get_actor_transform() for a in scene if isinstance(a, unreal.PlayerStart)]
assert levels.save_current_level()
export_layout(start)
