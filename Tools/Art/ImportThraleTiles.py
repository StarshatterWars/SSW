"""Run after ImportThrale to build the reusable urban and satellite kits."""
import unreal as u
from pathlib import Path
root=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
folder='/Game/Assets/Ground/Thrale'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
tools=u.AssetToolsHelpers.get_asset_tools()
u.SystemLibrary.execute_console_command(None,"Interchange.FeatureFlags.Import.FBX 0")
mat=assets.load_asset(folder+'/M_ThralePort')
assert mat
for i in range(8):
    name=f'SM_ThraleTile{i}'
    task=u.AssetImportTask()
    task.filename=str(root/'ArtSource/Assets/Thrale'/(name+'.fbx'))
    task.destination_path=folder
    task.replace_existing=True
    task.automated=True
    opt=u.FbxImportUI()
    opt.import_materials=False
    opt.import_textures=False
    data=opt.static_mesh_import_data
    data.auto_generate_collision=False
    data.combine_meshes=True
    data.generate_lightmap_u_vs=False
    data.vertex_color_import_option=u.VertexColorImportOption.REPLACE
    task.options=opt
    tools.import_asset_tasks([task])
    assert task.imported_object_paths
    mesh=assets.load_asset(folder+'/'+name)
    e=mesh.get_bounds().box_extent
    assert abs(e.x-200)<.1 and abs(e.y-200)<.1 and 10<e.z<165
    assert len(mesh.static_materials)==1
    mesh.set_material(0,mat)
    assert assets.save_loaded_asset(mesh,False)
    u.log('Thrale saved '+name+' '+str(e))
