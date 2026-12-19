"""Import Orion's authored deck hardware. FBX centimetres, native materials, no collision."""
import unreal as u
from pathlib import Path
root=Path(u.Paths.project_dir()).resolve()
base='/Game/Models/Orion/'
folder=base+'LaunchBay'
mats={k:u.load_asset(v) for k,v in dict(Graphite=base+'RoomEquipment/M_OrionGraphite',
    Lens=base+'CommonRooms/M_OrionVendingStatusCyan', Steel=base+'Corridors/M_OrionCeilingPipe_BrushedSteel',
    Band='/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandBlue').items()}
assert all(mats.values())
for suffix,length in [('DeckLens',80),('Greyhound',113),('LaunchBar',101.5),('Catapult',8840)]:
    name='SM_Orion'+suffix
    task=u.AssetImportTask()
    task.filename=str(root/'ArtSource'/'Catapult'/(name+'.fbx'))
    task.destination_path=folder
    task.destination_name=name
    task.automated=True
    task.replace_existing=True
    task.save=False
    options=u.FbxImportUI()
    options.import_mesh=True
    options.import_as_skeletal=False
    options.import_materials=False
    options.import_textures=False
    data=options.static_mesh_import_data
    data.set_editor_property('auto_generate_collision',False)
    data.set_editor_property('combine_meshes',True)
    data.set_editor_property('generate_lightmap_u_vs',True)
    task.options=options
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    obj=u.load_asset(folder+'/'+name)
    assert obj
    bounds=obj.get_bounding_box()
    u.log('CAT_CHECK %s %s %s %s'%(name,bounds.min,bounds.max,[slot.material_slot_name for slot in obj.static_materials]))
    assert abs(bounds.max.x-bounds.min.x-length)<.35
    if suffix in ('Catapult','LaunchBar'):assert bounds.max.x>length*.85
    for i,slot in enumerate([slot.material_slot_name for slot in obj.static_materials]):
        obj.set_material(i,mats[str(slot)])
    assert u.EditorAssetLibrary.save_loaded_asset(obj,False)
    u.log('CAT_OK '+name)
