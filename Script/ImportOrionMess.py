from pathlib import Path
import unreal as u
root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
for path in sorted((root/'ArtSource/Assets/Orion/Mess').glob('SM_Orion*.fbx')):
    t=u.AssetImportTask()
    t.set_editor_properties(dict(filename=str(path.resolve()),destination_path='/Game/Models/Orion/CommonRooms',
        destination_name=path.stem,automated=True,replace_existing=True,save=False))
    opt=u.FbxImportUI()
    opt.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_materials=False,import_textures=False))
    opt.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=True))
    t.options=opt
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([t])
    mesh=u.load_asset('/Game/Models/Orion/CommonRooms/'+path.stem)
    assert mesh,path
    e=mesh.get_bounds().box_extent
    u.log('MessGeometry '+path.stem+' '+str((e.x*2,e.y*2,e.z*2)))
    for i,slot in enumerate(mesh.get_editor_property('static_materials')):
        name=str(slot.get_editor_property('material_slot_name')).split('.')[0]
        u.log('MessSlot '+name)
        material=u.load_asset('/Game/Models/Orion/Equipment/LowerDeckIndustrial/'+name)
        assert material,name
        mesh.set_material(i,material)
    assert assets.save_loaded_asset(mesh,False)
u.log('OrionMessReady')
