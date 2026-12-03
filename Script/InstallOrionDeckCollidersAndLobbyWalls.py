"""Finish the welded deck surfaces and line the freight lobbies."""
from pathlib import Path
import re
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
slabs = {}
for actor in scene:
    match = re.fullmatch(r'Deck (\d+) welded slab', actor.get_actor_label())
    if match:
        slabs[int(match[1])] = actor
assert set(slabs) == set(range(5, 15)), sorted(slabs)
for deck, actor in sorted(slabs.items()):
    component = actor.static_mesh_component
    mesh = component.static_mesh
    body = mesh.get_editor_property('body_setup')
    assert body, deck
    body.set_editor_property('collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    component.set_collision_profile_name('BlockAll')
    assert assets.save_loaded_asset(mesh, False)
    unreal.log(f'ORION_FBX_COMPLEX_COLLISION Deck {deck}')

folder = 'Orion freight lobby interior walls'
assert not any(str(a.get_folder_path()) == folder for a in scene)
cube = assets.load_asset('/Engine/BasicShapes/Cube')
matte = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
heights = {5: 7200, 6: 5100, 7: 3800, 8: 2825, 9: 1830, 10: 185.8252861, 11: -234.1747139}
for deck, z in heights.items():
    for side, name in ((-1, 'Port'), (1, 'Starboard')):
        for x in (11008, 12192):
            wall = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(x,side*3408,z+159))
            wall.set_actor_label(f'Deck {deck} {name} freight lobby wall')
            wall.set_folder_path(unreal.Name(folder))
            wall.set_actor_scale3d(unreal.Vector(.16,7.76,3.18))
            wall.static_mesh_component.set_static_mesh(cube)
            wall.static_mesh_component.set_material(0, matte)
            wall.static_mesh_component.set_collision_profile_name('BlockAll')
assert levels.save_current_level()
export_layout(start)
unreal.log('ORION_SLAB_COLLIDERS_AND_LOBBY_WALLS_BAKED')
