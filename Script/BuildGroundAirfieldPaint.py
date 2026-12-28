"""Build faction signage from the existing Janek palette without changing donor materials."""
import unreal as u

assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
edit = u.MaterialEditingLibrary
folder = '/Game/Assets/Ground/JanekAirbase/'
fleet = '/Game/Models/FleetFinish/Insignia/'

def copy_once(source, name):
    path = folder + name
    return assets.load_asset(path) if assets.does_asset_exist(path) else assets.duplicate_asset(source, path)

for nation in ('Marakan', 'Dantari', 'Civilian'):
    if nation != 'Civilian':
        seal = copy_once(fleet+'M_Fleet'+nation+'Insignia', 'M_'+nation+'Mark')
        seal.set_editor_property('used_with_instanced_static_meshes', True)
        edit.recompile_material(seal)
        assert assets.save_loaded_asset(seal, False)
    generator = copy_once(folder+'M_JanekGenerator', 'M_'+nation+'Generator')
    stamp = edit.get_material_property_input_node(generator, u.MaterialProperty.MP_BASE_COLOR)
    assert isinstance(stamp, u.MaterialExpressionCustom)
    if nation == 'Civilian':
        code = stamp.get_editor_property('code')
        assert 'replacement' in code
        stamp.set_editor_property('code', code.replace('lerp(Original.rgb, replacement, region)', 'lerp(Original.rgb, navy, region)'))
    else:
        nodes = edit.get_inputs_for_material_expression(generator, stamp)
        logo, = [n for n in nodes if isinstance(n, u.MaterialExpressionTextureObject)]
        texture = assets.load_asset(fleet+'T_'+nation+'Logo')
        assert texture
        logo.set_editor_property('texture', texture)
    edit.recompile_material(generator)
    assert assets.save_loaded_asset(generator, False)
    u.log('Ground paint saved '+nation)
u.log('Ground paint complete')
