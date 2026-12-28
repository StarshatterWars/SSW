"""Import only Eagle rack variants. Keep material assignments from flight models."""
import unreal as u
from pathlib import Path
root=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
tools=u.AssetToolsHelpers.get_asset_tools()
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
u.SystemLibrary.execute_console_command(None,"Interchange.FeatureFlags.Import.FBX 0")
folder='/Game/Models/Weapons/Eagle'
for label in ['Javelin','Vector','Harpoon','Hammer']:
    original=assets.load_asset('/Game/Models/Weapons/'+label+'/'+label.lower())
    name='SM_Eagle_'+label
    task=u.AssetImportTask()
    task.filename=str(root/'ArtSource/Assets/Weapons/Eagle'/(name+'.fbx'))
    task.destination_path=folder
    task.replace_existing=True
    task.automated=True
    opt=u.FbxImportUI()
    opt.import_materials=False
    opt.import_textures=False
    opt.static_mesh_import_data.auto_generate_collision=False
    opt.static_mesh_import_data.combine_meshes=True
    task.options=opt
    tools.import_asset_tasks([task])
    assert task.imported_object_paths
    body=assets.load_asset(folder+'/'+name)
    before=original.get_bounds().box_extent
    after=body.get_bounds().box_extent
    u.log(f'Eagle store {label} original {before} rack {after}')
    assert abs(after.y/before.y-.82)<.01 and abs(after.x/before.x-1)<.01
    assert len(original.static_materials)==len(body.static_materials)
    for i,slot in enumerate(body.static_materials):
        src=next((j for j,x in enumerate(original.static_materials)
                  if x.material_slot_name==slot.material_slot_name),i)
        body.set_material(i,original.get_material(src))
    assert assets.save_loaded_asset(body,False)
u.log("Eagle store import complete")
