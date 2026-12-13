"""Mount handed Deck 11 directories beside the frame signs on the main spine."""
from pathlib import Path
import re
import sys

import unreal

root = Path(unreal.Paths.project_dir())
sys.path.insert(0, str(root / 'Script'))
from ExportOrionLaunchLayout import export_layout

assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
edit = unreal.MaterialEditingLibrary
destination = '/Game/ThirdPerson/OrionWayfinding/FramePlans'
folder = 'Orion Deck 11 main corridor directories'
plane = assets.load_asset('/Engine/BasicShapes/Plane')
width = 240

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
          if isinstance(actor, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
walls = []
signs = {}
for actor in scene:
    if isinstance(actor, unreal.StaticMeshActor) and not actor.is_hidden_ed():
        center, extent = actor.get_actor_bounds(False)
        if 299 <= abs(center.y)-extent.y <= 303 and extent.y > 4 and extent.z > 145:
            walls.append((center, extent))
    if str(actor.get_folder_path()) != 'Orion Deck 11 corridor finishes/Frame headers':
        continue
    if isinstance(actor, unreal.TextRenderActor):
        match = re.fullmatch(r'D11-F(\d{2})-C', str(actor.text_render.text))
        if match:
            position = actor.get_actor_location()
            signs[int(match[1]), 1 if position.y > 0 else -1] = position
assert set(signs) == {(frame,side) for frame in range(1,11) for side in (-1,1)}

placements = {}
for (frame,side), sign in sorted(signs.items()):
    z = sign.z-65
    # Use wall runs next to the frame headers and keep clear of the miniature maps.
    offsets = (-900, -1050) if frame == 8 else (285, 360, 440, 520, 620)
    for distance in offsets:
        x = sign.x+distance
        matching = [abs(c.y)-e.y for c,e in walls if c.y*side > 0
                    and abs(x-c.x)+width/2+3 < e.x and abs(z-c.z)+width*9/32 < e.z]
        if matching:
            placements[frame,side] = unreal.Vector(x,side*(min(matching)-2),z)
            break
assert len(placements) == 20, sorted(set(signs)-set(placements))

materials = {}
for side, hand in ((-1,'Port'), (1,'Starboard')):
    name = f'D11_{hand}Wall'
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(root / f'ArtSource/UI/D11-{hand}Wall.png'),
                           destination_path=destination, destination_name=f'T_{name}', automated=True,
                           replace_existing=True, save=False, factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    asset_tools.import_asset_tasks([task])
    texture_path, = task.imported_object_paths
    texture = assets.load_asset(texture_path)
    assert isinstance(texture, unreal.Texture2D)
    assert (texture.blueprint_get_size_x(), texture.blueprint_get_size_y()) == (3840,2160)
    assert assets.save_loaded_asset(texture, False)

    path = f'{destination}/M_{name}'
    material = assets.load_asset(path) if assets.does_asset_exist(path) else asset_tools.create_asset(
        f'M_{name}', destination, unreal.Material, unreal.MaterialFactoryNew())
    edit.delete_all_material_expressions(material)
    material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property('used_with_instanced_static_meshes', True)
    sample = edit.create_material_expression(material, unreal.MaterialExpressionTextureSample, -220, 0)
    sample.set_editor_property('texture', texture)
    assert edit.connect_material_property(sample, 'RGB', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material, False)
    materials[side] = material

for actor in scene:
    if str(actor.get_folder_path()) == folder:
        assert actors.destroy_actor(actor)

for (frame,side), location in placements.items():
    rotation = unreal.MathLibrary.make_rotation_from_axes(
        unreal.Vector(-side, 0, 0), unreal.Vector(0, 0, -1), unreal.Vector(0, -side, 0))
    panel = actors.spawn_actor_from_class(unreal.StaticMeshActor, location, rotation)
    panel.set_actor_label(f'D11-F{frame:02d} directory / {"port" if side < 0 else "starboard"}')
    panel.set_folder_path(unreal.Name(folder))
    panel.set_actor_scale3d(unreal.Vector(width/100, width*9/1600, 1))
    panel.static_mesh_component.set_static_mesh(plane)
    panel.static_mesh_component.set_material(0, materials[side])
    panel.set_actor_enable_collision(False)
    panel.static_mesh_component.set_collision_profile_name('NoCollision')
    panel.static_mesh_component.set_cast_shadow(False)

assert levels.save_current_level()
export_layout(start)
layout = assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
assert layout
for side, material in materials.items():
    groups = [group for group in layout.get_editor_property('mesh_groups')
              if material in group.get_editor_property('materials')]
    assert sum(len(group.get_editor_property('transforms')) for group in groups) == 10, side
    assert all(not group.get_editor_property('walk_collision') for group in groups), side
unreal.log(f'ORION_D11_DIRECTORIES_EXPORTED {len(placements)}')
unreal.SystemLibrary.quit_editor()
