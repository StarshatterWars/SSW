"""Project the original hangar atlas onto both Orion recovery deck floors."""
import unreal


def apply_floor_material():
    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    edit = unreal.MaterialEditingLibrary
    folder = "/Game/ThirdPerson/OrionRecoveryLandingStripe"
    material = assets.load_asset(f"{folder}/M_RecoveryLandingGraphite")
    atlas = assets.load_asset("/Game/Models/Orion/Hangar_D_4K")
    assert material and atlas
    assert atlas.blueprint_get_size_x() == atlas.blueprint_get_size_y() == 4096
    for channel in (unreal.MaterialProperty.MP_NORMAL, unreal.MaterialProperty.MP_ROUGHNESS,
                    unreal.MaterialProperty.MP_METALLIC):
        assert edit.get_material_property_input_node(material, channel), channel
    base_color = unreal.MaterialProperty.MP_BASE_COLOR
    existing = edit.get_material_property_input_node(material, base_color)

    def node(kind, x, y):
        return edit.create_material_expression(material, kind, x, y)

    local = node(unreal.MaterialExpressionPreSkinnedPosition, -900, -150)
    coordinates = node(unreal.MaterialExpressionCustom, -620, -150)
    coordinates.set_editor_property("description", "Orion recovery floor atlas UV")
    coordinates.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    position = unreal.CustomInput()
    position.set_editor_property("input_name", "DeckPosition")
    coordinates.set_editor_property("inputs", [position])
    # Both meshes share Orion's origin. The backing is 164 by 237 hull units
    # and the saved meshes are in full-size centimeters. Put the painted
    # threshold at the transfer doors and mirror across the ship centerline.
    coordinates.set_editor_property("code", """
        const float cmPerHullUnit = 100.0 * 2230.0 / 2381.7743;
        const float2 bayUV = saturate(float2(
            (DeckPosition.y / cmPerHullUnit + 635.0) / 237.0,
            (abs(DeckPosition.x) / cmPerHullUnit - 195.0) / 164.0));
        return lerp(float2(230.5, 3228.5), float2(4030.5, 4011.5), bayUV) / 4096.0;
    """)
    interpolator = node(unreal.MaterialExpressionVertexInterpolator, -410, -150)
    source = existing if isinstance(existing, unreal.MaterialExpressionTextureSample) else node(
        unreal.MaterialExpressionTextureSample, -230, -150
    )
    source.set_editor_property("texture", atlas)
    source.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    assert edit.connect_material_expressions(local, "", coordinates, "DeckPosition")
    assert edit.connect_material_expressions(coordinates, "", interpolator, "")
    assert edit.connect_material_expressions(interpolator, "", source, "UVs")
    assert edit.connect_material_property(source, "RGB", base_color)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material)
    unreal.log("Orion recovery floor now uses the original 4K hangar atlas")


apply_floor_material()
