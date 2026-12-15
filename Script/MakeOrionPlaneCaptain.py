"""Make the brown plane captain suit from the fitted Orion white armor."""
import unreal as ue

assets = ue.EditorAssetLibrary
edit = ue.MaterialEditingLibrary
base = '/Game/OrionWardrobe/Equipment/M_OrionFlightArmor'
target = base + 'Brown'
if not assets.does_asset_exist(target):
    mat = assets.duplicate_asset(base + 'White', target)
    pin = ue.MaterialProperty.MP_BASE_COLOR
    original = edit.get_material_property_input_node(mat, pin)
    if not original:
        raise RuntimeError("White flight armor has no connected base color")
    tint = edit.create_material_expression(mat, ue.MaterialExpressionConstant3Vector, -450, -500)
    tint.set_editor_property('constant', ue.LinearColor(0.41, 0.156, 0.058, 1.0))
    result = edit.create_material_expression(mat, ue.MaterialExpressionMultiply, -230, -380)
    assert edit.connect_material_expressions(original, '', result, 'A')
    assert edit.connect_material_expressions(tint, '', result, 'B')
    assert edit.connect_material_property(result, '', pin)
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat, False)
    ue.log('Orion plane captain material saved')
