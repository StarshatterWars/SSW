"""Import all 28 Orion wall deck-plan variants as streaming textures."""
from pathlib import Path
import unreal

root=Path(unreal.Paths.project_dir())/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
destination='/Game/ThirdPerson/OrionWayfinding/DeckPlans'
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert assets.does_directory_exist(destination) or assets.make_directory(destination)
tasks=[]
for deck in range(14,0,-1):
    for side in ('Port','Starboard'):
        name=f'Orion_D{deck:02d}_{side}Wall'
        source=root/f'{name}.png'
        assert source.is_file(),source
        task=unreal.AssetImportTask()
        for prop,value in dict(filename=str(source),destination_path=destination,automated=True,
                               replace_existing=True,save=False).items():
            task.set_editor_property(prop,value)
        tasks.append(task)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
for task in tasks:
    path,=task.get_editor_property('imported_object_paths')
    texture=assets.load_asset(path)
    assert isinstance(texture,unreal.Texture2D),path
    assert (texture.blueprint_get_size_x(),texture.blueprint_get_size_y())==(3840,2160),path
    texture.set_editor_property('lod_group',unreal.TextureGroup.TEXTUREGROUP_WORLD)
    texture.set_editor_property('never_stream',False)
    assert assets.save_loaded_asset(texture,False)
unreal.log(f'ORION_DECK_PLAN_TEXTURES_IMPORTED {len(tasks)}')
unreal.SystemLibrary.quit_editor()
