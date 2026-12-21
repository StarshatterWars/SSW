import unreal as u
path = "/Game/Hyper/ResourcePack/Environments/Weather/Materials"
name = "M_SSW_SurfaceRain"
assert not u.EditorAssetLibrary.does_asset_exist(path + "/" + name)
m = u.AssetToolsHelpers.get_asset_tools().create_asset(name, path, u.Material, u.MaterialFactoryNew())
m.set_editor_property("blend_mode", u.BlendMode.BLEND_TRANSLUCENT)
m.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
m.set_editor_property("two_sided", True)
ed = u.MaterialEditingLibrary
v = ed.create_material_expression(m, u.MaterialExpressionVertexColor, -300, 0)
assert ed.connect_material_property(v, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
assert ed.connect_material_property(v, "A", u.MaterialProperty.MP_OPACITY)
ed.recompile_material(m)
assert u.EditorAssetLibrary.save_loaded_asset(m)
