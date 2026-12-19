"""Set Falcon exterior and cockpit glass to the same gold finish."""
import json
from pathlib import Path
import unreal

assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
editor = unreal.MaterialEditingLibrary


def make_glass(path, face_opacity, rim_opacity):
    material = assets.load_asset(path)
    if not isinstance(material, unreal.Material):
        raise RuntimeError(f"Missing Falcon canopy material {path}")
    assert material.get_editor_property("blend_mode")==unreal.BlendMode.BLEND_TRANSLUCENT
    def input_node(prop,kind):
        node=editor.get_material_property_input_node(material,prop)
        assert isinstance(node,kind), (path,prop,node)
        return node
    tint=input_node(unreal.MaterialProperty.MP_BASE_COLOR,unreal.MaterialExpressionConstant3Vector)
    tint.set_editor_property("constant",unreal.LinearColor(.87,.74,.48,1.))
    spec=input_node(unreal.MaterialProperty.MP_SPECULAR,unreal.MaterialExpressionConstant)
    spec.set_editor_property("r",.19)
    opacity=input_node(unreal.MaterialProperty.MP_OPACITY,unreal.MaterialExpressionLinearInterpolate)
    opacity.set_editor_property("const_a",face_opacity)
    opacity.set_editor_property("const_b",rim_opacity)
    editor.recompile_material(material)
    if not assets.save_loaded_asset(material, only_if_is_dirty=False):
        raise RuntimeError(f"Failed to save {path}")


exterior = "/Game/Models/Falcon/glass"
interior = "/Game/Models/Cockpit/Falcon/M_FalconCanopy"
make_glass(exterior, 0.036, 0.115)
make_glass(interior, 0.012, 0.045)

checks = {}
for folder in ("/Game/Models/Falcon", "/Game/Models/Cockpit/Falcon", "/Game/Models/Cockpits/Falcon"):
    for path in assets.list_assets(folder, recursive=True, include_folder=False):
        data = assets.find_asset_data(path)
        if str(data.asset_class_path.asset_name) != "StaticMesh":
            continue
        mesh = assets.load_asset(path)
        materials = [slot.get_editor_property("material_interface") for slot in mesh.get_editor_property("static_materials")]
        if not any(mat and mat.get_path_name().split(".")[0] in (exterior, interior) for mat in materials):
            continue
        # These parts use translucent glass and require their standard mesh sections.
        settings = mesh.get_editor_property("nanite_settings")
        enabled = settings.enabled
        if enabled:
            settings.enabled = False
            mesh.set_editor_property("nanite_settings", settings)
            if not assets.save_loaded_asset(mesh, only_if_is_dirty=False):
                raise RuntimeError(f"Failed to save {path} with standard translucent sections")
        checks[path] = {"uses_standard_sections": not mesh.get_editor_property("nanite_settings").enabled,
                        "nanite_was_enabled": enabled}
if not any("FalconCanopy" in path for path in checks):
    raise RuntimeError("The boarding canopy did not reference the revised glass.")
out = Path(unreal.Paths.project_dir()) / "Saved/FalconGlassAssets.json"
out.write_text(json.dumps(checks, indent=2), encoding="utf-8")
unreal.log("SSW_FALCON_GLASS " + json.dumps(checks))
