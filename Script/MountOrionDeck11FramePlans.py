"""Mount the Deck 11 frame plans on both sides of the live spine."""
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
destination = '/Game/ThirdPerson/OrionWayfinding/FramePlans'
folder = 'Orion Deck 11 frame plans'

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
signs = {}
for a in scene:
    if str(a.get_folder_path()) != 'Orion Deck 11 corridor finishes/Frame headers' or not isinstance(a, unreal.TextRenderActor):
        continue
    match = re.fullmatch(r'D11-F(\d{2})-C', str(a.text_render.text))
    if match:
        loc = a.get_actor_location()
        signs[int(match[1]), 1 if loc.y > 0 else -1] = loc
assert set(signs) == {(frame, side) for frame in range(1, 11) for side in (-1, 1)}, signs

plane = assets.load_asset('/Engine/BasicShapes/Plane')
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
edit = unreal.MaterialEditingLibrary
materials = {}
for frame in range(1, 11):
    name = f'D11_F{frame:02d}'
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(root / f'ArtSource/UI/D11-F{frame:02d}.png'),
                           destination_path=destination, destination_name=f'T_{name}',
                           automated=True, replace_existing=True, save=False, factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    asset_tools.import_asset_tasks([task])
    texture_path, = task.imported_object_paths
    texture = assets.load_asset(texture_path)
    assert isinstance(texture, unreal.Texture2D)
    assert (texture.blueprint_get_size_x(), texture.blueprint_get_size_y()) == (1920, 1700)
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
    materials[frame] = material

for a in scene:
    if str(a.get_folder_path()) == folder:
        assert actors.destroy_actor(a)

for (frame, side), loc in sorted(signs.items()):
    rotation = unreal.MathLibrary.make_rotation_from_axes(
        unreal.Vector(-side, 0, 0), unreal.Vector(0, 0, -1), unreal.Vector(0, -side, 0))
    panel = actors.spawn_actor_from_class(unreal.StaticMeshActor,
        unreal.Vector(loc.x, loc.y - side, loc.z - 79), rotation)
    panel.set_actor_label(f'D11-F{frame:02d} frame plan - {"port" if side < 0 else "starboard"}')
    panel.set_folder_path(unreal.Name(folder))
    panel.set_actor_scale3d(unreal.Vector(1.15, 1.15 * 1700 / 1920, 1))
    panel.static_mesh_component.set_static_mesh(plane)
    panel.static_mesh_component.set_material(0, materials[frame])
    panel.set_actor_enable_collision(False)
    panel.static_mesh_component.set_collision_profile_name('NoCollision')
    panel.static_mesh_component.set_cast_shadow(False)
    unreal.log(f'ORION_FRAME_PLAN {frame} {side} {loc.x} {loc.y} {loc.z}')

assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_FRAME_PLANS_EXPORTED {len(signs)}')
unreal.SystemLibrary.quit_editor()

