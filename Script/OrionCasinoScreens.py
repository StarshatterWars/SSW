"""Build Alliance MWR equipment and unlit cabinet displays. Run OrionMWR.ps1 first."""
import unreal as u
from pathlib import Path
folder='/Game/ThirdPerson/OrionRecreation'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
edit=u.MaterialEditingLibrary
navy=assets.load_asset('/Game/Models/Orion/CommonRooms/M_OrionVendingNavy')
steel=assets.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')
cyan=assets.load_asset('/Game/Models/Orion/CommonRooms/M_OrionVendingStatusCyan')
assert navy and steel and cyan
for name in ('SM_GameTable','SM_ArcadeMachine','SM_Chair','SM_Register'):
    dest=folder+'/'+name
    sub='RingGamePokerBlueprint/' if name in ('SM_GameTable','SM_Register') else ''
    src='/Game/TeddysPokerClub/'+sub+'Meshes/'+name
    mesh=assets.load_asset(dest) if assets.does_asset_exist(dest) else assets.duplicate_asset(src,dest)
    assert mesh,dest
    for i,slot in enumerate(assets.load_asset(src).get_editor_property('static_materials')):
        tag=str(slot.get_editor_property('material_slot_name'))+' '+slot.get_editor_property('material_interface').get_name()
        mesh.set_material(i,cyan if 'Light' in tag else steel if 'Metal' in tag or 'Chrome' in tag else navy)
    assert assets.save_loaded_asset(mesh,False)
    u.log('MWR model '+dest)
for label in ('BLACKJACK','VIDEO POKER','BINGO','DICE SLOTS','SLOTS'):
    base='T_MWR_'+label.replace(' ','')
    task=u.AssetImportTask()
    file=Path(u.Paths.project_dir()).resolve()/'ArtSource/UI/Orion/MWR'/(base+'.png')
    task.set_editor_properties(dict(filename=str(file),destination_path=folder,automated=True,replace_existing=True,save=True))
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex=assets.load_asset(folder+'/'+base)
    assert tex,base
    name='M_CV6_'+label.replace(' ','')
    mat=assets.load_asset(folder+'/'+name) if assets.does_asset_exist(folder+'/'+name) else u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder,u.Material,u.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property('shading_model',u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('two_sided',True)
    node=edit.create_material_expression(mat,u.MaterialExpressionTextureSample,-340,0)
    node.set_editor_property('texture',tex)
    assert edit.connect_material_property(node,'RGB',u.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False)
    u.log('RecScreen '+name)
