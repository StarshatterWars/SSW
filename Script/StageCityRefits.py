"""Stage near-detail versions separately until Phase 8 placement and LOD tests."""
from pathlib import Path
import unreal as u
src=Path(u.Paths.project_dir())/'ArtSource/Assets/Buildings/Refit'
dest='/Game/Models/Buildings/Refit'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
for i in range(3):
    name='SM_City0%d_Refit'%i
    old=assets.load_asset('/Game/Models/Buildings/City0%d/SM_City0%d'%(i,i))
    if '-CheckCities' not in u.SystemLibrary.get_command_line().split():
        opt=u.FbxImportUI()
        opt.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_textures=False,import_materials=False,automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH))
        opt.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=False))
        task=u.AssetImportTask()
        task.set_editor_properties(dict(filename=str(src/(name+'.fbx')),destination_path=dest,destination_name=name,options=opt,automated=True,save=False,replace_existing=True,replace_existing_settings=True))
        u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        mesh=assets.load_asset(dest+'/'+name)
        slots=mesh.get_editor_property('static_materials')
        original=old.get_editor_property('static_materials')
        assert len(original)==len(slots)==2
        for j,slot in enumerate(slots):
            assert str(slot.get_editor_property('material_slot_name'))==str(original[j].get_editor_property('material_slot_name'))
            slot.set_editor_property('material_interface',old.get_material(j))
            slots[j]=slot
        mesh.set_editor_property('static_materials',slots)
        assert assets.save_loaded_asset(mesh,False)
    mesh=assets.load_asset(dest+'/'+name)
    assert all(mesh.get_material(j)==old.get_material(j) for j in (0,1))
    a,b=old.get_bounds(),mesh.get_bounds()
    for v in [a.origin-b.origin,a.box_extent-b.box_extent]:
        assert max(abs(v.x),abs(v.y))<.1,(name,v)
    assert abs((a.origin.z-a.box_extent.z)-(b.origin.z-b.box_extent.z))<.1
    u.log('LENS '+name+' verified placement and materials')
