"""Import the Blender-authored Zodiac hull and pressure liner into Unreal."""
from pathlib import Path

import unreal as ue

source = Path(ue.Paths.project_dir()) / "ArtSource/Assets/AllianceFighters/Zodiac"
folder = "/Game/Models/Zodiac/Interior"
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)
tools = ue.AssetToolsHelpers.get_asset_tools()
materials = ue.MaterialEditingLibrary


def slot_materials(mesh):
    return {
        str(slot.get_editor_property("imported_material_slot_name")):
            slot.get_editor_property("material_interface")
        for slot in mesh.get_editor_property("static_materials")
    }


def import_static_mesh(name):
    task = ue.AssetImportTask()
    task.filename = str(source / f"{name}.fbx")
    task.destination_path = folder
    task.replace_existing = True
    task.automated = True
    options = ue.FbxImportUI()
    options.set_editor_property("automated_import_should_detect_type", False)
    options.set_editor_property("mesh_type_to_import", ue.FBXImportType.FBXIT_STATIC_MESH)
    options.import_materials = False
    options.import_textures = False
    options.static_mesh_import_data.combine_meshes = True
    options.static_mesh_import_data.auto_generate_collision = False
    options.static_mesh_import_data.normal_import_method = ue.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = options
    tools.import_asset_tasks([task])
    assert task.imported_object_paths, name
    mesh = assets.load_asset(f"{folder}/{name}")
    assert isinstance(mesh, ue.StaticMesh), name
    return mesh


def apply_slots(mesh, mapping):
    for index, name in enumerate(slot_materials(mesh)):
        material = mapping.get(name)
        assert material, (mesh.get_name(), name)
        mesh.set_material(index, material)


glass_name = "M_Zodiac_PressureGlass"
glass_path = f"{folder}/{glass_name}"
glass = assets.load_asset(glass_path) if assets.does_asset_exist(glass_path) else tools.create_asset(
    glass_name, folder, ue.Material, ue.MaterialFactoryNew())
glass.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
glass.set_editor_property("two_sided", True)
glass.set_editor_property("translucency_lighting_mode", ue.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
materials.delete_all_material_expressions(glass)
tint = materials.create_material_expression(glass, ue.MaterialExpressionConstant3Vector, -330, 0)
tint.set_editor_property("constant", ue.LinearColor(.27, .34, .40, 1.))
materials.connect_material_property(tint, "", ue.MaterialProperty.MP_BASE_COLOR)
for prop, value in ((ue.MaterialProperty.MP_ROUGHNESS, .31), (ue.MaterialProperty.MP_SPECULAR, .22)):
    expression = materials.create_material_expression(glass, ue.MaterialExpressionConstant, -330, 150)
    expression.set_editor_property("r", value)
    materials.connect_material_property(expression, "", prop)
fresnel = materials.create_material_expression(glass, ue.MaterialExpressionFresnel, -540, 240)
fresnel.set_editor_property("exponent", 3.5)
fresnel.set_editor_property("base_reflect_fraction", .04)
opacity = materials.create_material_expression(glass, ue.MaterialExpressionLinearInterpolate, -290, 240)
opacity.set_editor_property("const_a", .14)
opacity.set_editor_property("const_b", .47)
materials.connect_material_expressions(fresnel, "", opacity, "Alpha")
materials.connect_material_property(opacity, "", ue.MaterialProperty.MP_OPACITY)
materials.recompile_material(glass)

beacon_name = "M_Zodiac_AntennaLight"
beacon_path = f"{folder}/{beacon_name}"
beacon = assets.load_asset(beacon_path) if assets.does_asset_exist(beacon_path) else tools.create_asset(
    beacon_name, folder, ue.Material, ue.MaterialFactoryNew())
materials.delete_all_material_expressions(beacon)
tip_color = materials.create_material_expression(beacon, ue.MaterialExpressionConstant3Vector, -330, 0)
tip_color.set_editor_property("constant", ue.LinearColor(.18, .48, .60, 1.))
materials.connect_material_property(tip_color, "", ue.MaterialProperty.MP_BASE_COLOR)
tip_glow = materials.create_material_expression(beacon, ue.MaterialExpressionConstant3Vector, -330, 150)
tip_glow.set_editor_property("constant", ue.LinearColor(.36, .90, 1.18, 1.))
materials.connect_material_property(tip_glow, "", ue.MaterialProperty.MP_EMISSIVE_COLOR)
materials.recompile_material(beacon)

previous_hull = assets.load_asset(f"{folder}/SM_ZodiacBoardingHull")
previous_materials = slot_materials(previous_hull)
ue.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.FBX 0")
hull = import_static_mesh("SM_ZodiacBoardingHull")
assert "ZodiacPressureGlass" in slot_materials(hull)
apply_slots(hull, {
    **previous_materials,
    "TerellianRoofArmor": assets.load_asset(f"{folder}/M_Zodiac_TerellianRoofArmor"),
    "ZodiacPressureGlass": glass,
    "ZodiacAntennaLight": beacon,
    "ZodiacNoseIntake": assets.load_asset(f"{folder}/M_Zodiac_TerellianGunmetal"),
})
# The transparent slot needs the standard mesh path on this mixed-material hull.
settings = hull.get_editor_property("nanite_settings")
settings.set_editor_property("enabled", False)
hull.set_editor_property("nanite_settings", settings)
liner = import_static_mesh("SM_ZodiacPressureLiner")
apply_slots(liner, {
    "ZodiacPressureLiner": assets.load_asset(f"{folder}/M_Zodiac_TerellianRoofArmor"),
    "ZodiacWindowFrame": assets.load_asset(f"{folder}/M_Zodiac_TerellianSatinTitanium"),
})
settings = liner.get_editor_property("nanite_settings")
settings.set_editor_property("enabled", True)
liner.set_editor_property("nanite_settings", settings)

assert sum(1 for material in slot_materials(hull).values() if material == glass) == 1
assert sum(1 for material in slot_materials(hull).values() if material == beacon) == 1
for asset in (hull, liner, glass, beacon):
    assert assets.save_loaded_asset(asset, False), asset.get_name()
ue.log("ZODIAC_PRESSURE_LINER_AND_WINDOWS_SAVED")
