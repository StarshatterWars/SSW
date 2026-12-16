"""Run with UnrealEditor-Cmd after ExportOrionLogistics.py. Retain 1:1 units and Orion materials."""
import unreal as u
from pathlib import Path
root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
tools=u.AssetToolsHelpers.get_asset_tools()
def collision_count(obj):
    geom=obj.get_editor_property('body_setup').get_editor_property('agg_geom')
    return sum(len(geom.get_editor_property(k)) for k in ('box_elems','convex_elems','sphere_elems','sphyl_elems'))
folder='/Game/Models/Orion/Equipment/Logistics'
metal='LaunchBay/TransferDoors/M_LaunchTransfer_OrionBlue'
paths=dict(Amber='CommonRooms/M_OrionVendingAmber',Blue=metal+'GunmetalArmor',
    Gunmetal=metal+'GunmetalRecess',Steel='Corridors/M_OrionCeilingPipe_BrushedSteel',
    Rubber='Bridge/M_OrionCommandGreyElastomer',Titanium=metal+'GrayBrushedTitanium')
palette={'Logistics'+k:assets.load_asset('/Game/Models/Orion/'+v) for k,v in paths.items()}
assert all(palette.values()),palette
for name in ('SM_OrionAircraftTug','SM_OrionSupplyCrate','SM_OrionMissileCrate'):
    path=folder+'/'+name
    if not assets.does_asset_exist(path):
        task=u.AssetImportTask()
        task.filename=str(root/'ArtSource/GameFBX/OrionEquipment/Logistics'/(name+'.fbx'))
        task.destination_path=folder
        task.destination_name=name
        task.automated=True
        task.save=False
        options=u.FbxImportUI()
        options.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_materials=False,import_textures=False))
        options.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=True,generate_lightmap_u_vs=False))
        task.options=options
        tools.import_asset_tasks([task])
    obj=assets.load_asset(path)
    assert obj,path
    b=obj.get_bounding_box()
    slots=[str(s.material_slot_name) for s in obj.get_editor_property('static_materials')]
    u.log(f'LOGISTICS {name} {b.min} {b.max} {slots} collision={collision_count(obj)}')
    assert abs(b.min.z)<1 and abs(b.max.z-(98 if 'Missile' in name else 173))<2 and collision_count(obj)>0
    for i,slot in enumerate(slots):
        if obj.get_material(i)!=palette[slot]:obj.set_material(i,palette[slot])
    assert assets.save_loaded_asset(obj,True)
u.log('LOGISTICS_IMPORT_OK')
