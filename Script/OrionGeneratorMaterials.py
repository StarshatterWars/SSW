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
