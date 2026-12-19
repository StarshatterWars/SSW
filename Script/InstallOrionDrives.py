"""Import fitted shell and shared outboard drive trim into the Orion layout."""
from pathlib import Path
import unreal as u
root=Path(u.Paths.project_dir())
folder=root/'ArtSource/Assets/Orion'
dest='/Game/Models/Orion/Engineering'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
def load(name):
    opt=u.FbxImportUI()
    opt.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_textures=False,import_materials=False,automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH))
    opt.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=False))
    task=u.AssetImportTask()
    task.set_editor_properties(dict(filename=str(folder/(name+'.fbx')),destination_path=dest,destination_name=Path(name).name,options=opt,automated=True,save=False,replace_existing=True,replace_existing_settings=True))
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh=assets.load_asset(dest+'/'+Path(name).name)
    assert mesh
    return mesh
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
groups=list(layout.get_editor_property('mesh_groups'))
def meshname(g):
    m=g.get_editor_property('mesh')
    return m.get_name() if m else ''
groups=[g for g in groups if meshname(g)!='SM_OrionOutboardDrives']
hull,=[g for g in groups if meshname(g)=='OrionHullCommandWindows']
old=assets.load_asset('/Game/Models/Orion/Windows/OrionHullCommandWindows')
shell=load('Engineering/OrionHullCommandWindows')
assert (old.get_bounds().box_extent-shell.get_bounds().box_extent).length()<1.
mats={'Ceramic':'LaunchBay/TransferDoors/M_LaunchTransfer_OrionBlueGunmetalRecess','Gunmetal':'Bridge/M_OrionCommandGunmetal','Titanium':'Windows/M_OrionTitanium','PilotLight':'Windows/M_OrionHullLamp'}
original=old.get_editor_property('static_materials')
slots=shell.get_editor_property('static_materials')
assert len(slots)==len(original)+4,slots
for i,slot in enumerate(slots):
    label=str(slot.get_editor_property('imported_material_slot_name'))
    if i<len(original):
        assert label==str(original[i].get_editor_property('imported_material_slot_name')),label
        mat=old.get_material(i)
    else:
        mat=assets.load_asset('/Game/Materials/M_NavlightEmissive' if label=='PilotLight' else '/Game/Models/Orion/'+mats[label])
        if label=='PilotLight' and not mat.get_editor_property('used_with_instanced_static_meshes'):
            mat.set_editor_property('used_with_instanced_static_meshes',True)
            u.MaterialEditingLibrary.recompile_material(mat)
            assert assets.save_loaded_asset(mat,False)
        assert mat
    slot.set_editor_property('material_interface',mat)
    slots[i]=slot
shell.set_editor_property('static_materials',slots)
for i,slot in enumerate(slots):
    assert shell.get_material(i)==slot.get_editor_property('material_interface') and shell.get_material(i).get_name()!='WorldGridMaterial'
assert assets.save_loaded_asset(shell,False)
hull.set_editor_property('mesh',shell)
layout.set_editor_property('mesh_groups',groups)
assert assets.save_loaded_asset(layout,False)
u.log('ENG integrated hull installed '+str(len(slots))+' materials')
