"""Fit the editable ceiling kit over Orion's existing live crew passage and rebake it."""
from math import ceil
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
folder = 'Orion corridor ceiling kit'
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
          if isinstance(actor, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
ceiling, = (actor for actor in scene if isinstance(actor, unreal.StaticMeshActor)
            and actor.get_actor_label().lower().endswith('crew passage ceiling'))
center, extent = ceiling.get_actor_bounds(False)
assert extent.x > extent.y and extent.y >= 300, extent
for actor in scene:
    label = actor.get_actor_label().lower()
    if str(actor.get_folder_path()) == folder or label.endswith(('crew passage ceiling conduit', 'crew passage lighting')):
        assert actors.destroy_actor(actor)

def spawn(cls, name, point):
    actor = actors.spawn_actor_from_class(cls, point)
    assert actor
    actor.set_folder_path(unreal.Name(folder))
    actor.set_actor_label(name)
    return actor

prefix = '/Game/ThirdPerson/OrionWayfinding/Circulation/BP_OrionCorridorCeiling'
count = ceil(2 * extent.x / 300)
length = 2 * extent.x / count
roof_z = center.z - extent.z - .5
fixture_mesh = assets.load_asset('/Engine/BasicShapes/Cube')
fixture_material = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorDimCeiling')
assert fixture_mesh and fixture_material
for index in range(count):
    x = center.x - extent.x + (index + .5) * length
    junction = index in (3, 7)
    name = prefix + ('_Junction' if junction else '')
    cls = unreal.load_class(None, name + '.' + name.rsplit('/', 1)[1] + '_C')
    owner = spawn(cls, 'Corridor ceiling module', unreal.Vector(x, center.y, roof_z-14))
    owner.set_actor_scale3d(unreal.Vector(length/300, 1, 1))
    for component in owner.get_components_by_class(unreal.StaticMeshComponent):
        component.set_collision_profile_name('NoCollision')
    housing = spawn(unreal.StaticMeshActor, 'Crew passage ceiling fixture',
        unreal.Vector(x, center.y, roof_z-20))
    housing.set_actor_scale3d(unreal.Vector(.92,.32,.06))
    housing.static_mesh_component.set_static_mesh(fixture_mesh)
    housing.static_mesh_component.set_material(0, fixture_material)
    housing.static_mesh_component.set_collision_profile_name('NoCollision')
    light = spawn(unreal.PointLight, 'Crew passage fixture light', unreal.Vector(x, center.y, roof_z-65))
    component = light.get_component_by_class(unreal.PointLightComponent)
    component.set_editor_property('intensity_units', unreal.LightUnits.LUMENS)
    component.set_intensity(500)
    component.set_attenuation_radius(600)
    component.set_cast_shadows(False)
assert levels.save_current_level()
export_layout(start)
layout = assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
groups = layout.get_editor_property('mesh_groups')
pipe_count = sum(len(group.get_editor_property('transforms')) for group in groups
                 if group.get_editor_property('mesh').get_name() in ('SM_Pipeline_A_4m','SM_Pipeline_B_4m'))
assert pipe_count >= count*6+4, pipe_count
unreal.log(f'ORION_LIVE_CORRIDOR_KIT_BAKED modules={count} pipes={pipe_count}')
