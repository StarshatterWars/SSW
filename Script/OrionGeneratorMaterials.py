"""Enable the existing generator-room finishes on Orion instanced mesh groups."""
import unreal as u
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
for name in ('M_CONTROL_DESK','M_GENERATOR_LIGHT','M_GUARD_DESK_SCREEN','M_BASE'):
    mat=assets.load_asset('/Game/CITY_PACK/INTERIORS/GENERATOR_ROOM/MATERIALS/'+name)
    assert isinstance(mat,u.Material)
    if not mat.get_editor_property('used_with_instanced_static_meshes'):
        mat.set_editor_property('used_with_instanced_static_meshes',True)
        u.MaterialEditingLibrary.recompile_material(mat)
        assert assets.save_loaded_asset(mat,False)
    assert mat.get_editor_property('used_with_instanced_static_meshes')
    u.log('LENS instance support '+name)

# Some material instances retain an older static permutation even after
# their parent has been saved. Rebuild those overrides as well.
for path in ('/Game/CITY_PACK/INTERIORS/GENERATOR_ROOM/MATERIALS/MATERIAL_INSTANCES/MI_GLASS_TUBE',
             '/Game/SciFiResearchCenter/SciFiRefinery/Materials/MaterialInstances/MI_ReactorTank01',
             '/Game/SciFiResearchCenter/SciFiRefinery/Materials/MaterialInstances/MI_ReactorTank02'):
    instance=assets.load_asset(path)
    assert isinstance(instance,u.MaterialInstanceConstant)
    mat=instance
    while isinstance(mat,u.MaterialInstance):
        mat=mat.get_editor_property('parent')
    key='used_with_instanced_static_meshes'
    u.log('LENS '+path+' parent '+mat.get_path_name()+' flag '+str(mat.get_editor_property(key)))
    if '-CheckEngineering' not in u.SystemLibrary.get_command_line().split():
        if not mat.get_editor_property(key):
            mat.set_editor_property(key,True)
            u.MaterialEditingLibrary.recompile_material(mat)
            assert assets.save_loaded_asset(mat,False)
        u.MaterialEditingLibrary.update_material_instance(instance)
        assert assets.save_loaded_asset(instance,False)
    assert mat.get_editor_property(key)
