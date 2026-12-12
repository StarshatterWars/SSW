"""Import the source compass quads into Unreal at their authored size."""

import json
from pathlib import Path
import unreal


ROOT = Path(unreal.Paths.project_dir())
SOURCE = ROOT / "ArtSource/Assets/Compass"
DESTINATION = "/Game/Models/Overview"
OUT = ROOT / "Saved/CompassConversion/UnrealImport.json"
TOOLS = unreal.AssetToolsHelpers.get_asset_tools()
ASSETS = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
MATERIALS = unreal.MaterialEditingLibrary
SLOTS = {
    "CompassRing": ("CompassRing", "CompassRing1"),
    "CompassPointer": ("CompassPointer",),
    "PitchRing": ("PitchRing",),
}


def compass_material(name):
    asset_name = "M_" + name
    material = ASSETS.load_asset(f"{DESTINATION}/{asset_name}") if ASSETS.does_asset_exist(f"{DESTINATION}/{asset_name}") else None
    if material is None:
        material = TOOLS.create_asset(asset_name, DESTINATION, unreal.Material, unreal.MaterialFactoryNew())
    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property("two_sided", False)
    # The scale stays 1:1 at the ship pivot, so the hull can enclose the instrument.
    material.set_editor_property("disable_depth_test", True)
    texture = unreal.load_asset(f"/Game/UI/HUD/{name}")
    if texture is None:
        raise RuntimeError(f"Missing compass texture {name}")
    MATERIALS.delete_all_material_expressions(material)
    sample = MATERIALS.create_material_expression(material, unreal.MaterialExpressionTextureSample, -280, 80)
    sample.set_editor_property("texture", texture)
    color = MATERIALS.create_material_expression(material, unreal.MaterialExpressionConstant3Vector, -280, -140)
    color.set_editor_property("constant", unreal.LinearColor(2.0, 2.0, 2.0, 1.0))
    if not MATERIALS.connect_material_property(color, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError(f"Unable to connect compass color {name}")
    if not MATERIALS.connect_material_property(sample, "A", unreal.MaterialProperty.MP_OPACITY):
        raise RuntimeError(f"Unable to connect compass alpha {name}")
    MATERIALS.recompile_material(material)
    ASSETS.save_loaded_asset(material, only_if_is_dirty=False)
    return material


def import_mesh(name, names):
    options = unreal.FbxImportUI()
    options.automated_import_should_detect_type = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    options.import_mesh = True
    options.import_materials = False
    options.import_textures = False
    props = options.static_mesh_import_data
    props.import_uniform_scale = 1.0
    props.import_rotation = unreal.Rotator()
    props.auto_generate_collision = False
    props.generate_lightmap_u_vs = False
    props.set_editor_property("normal_import_method", unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS)

    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / f"{name}.obj")
    task.destination_path = DESTINATION
    task.destination_name = f"SM_{name}"
    task.automated = True
    task.replace_existing = True
    task.save = True
    task.options = options
    TOOLS.import_asset_tasks([task])
    objects = task.get_objects()
    mesh = next((obj for obj in objects if isinstance(obj, unreal.StaticMesh)), None)
    if mesh is None:
        raise RuntimeError(f"Unreal did not import {name}: {task.imported_object_paths}")
    nanite = mesh.get_editor_property("nanite_settings")
    if nanite.enabled:
        nanite.enabled = False
        mesh.set_editor_property("nanite_settings", nanite)
    slots = mesh.get_editor_property("static_materials")
    imported_names = []
    for index, slot in enumerate(slots):
        slot_name = str(slot.get_editor_property("imported_material_slot_name"))
        imported_names.append(slot_name)
        material_name = slot_name if slot_name in names else names[min(index, len(names) - 1)]
        mesh.set_material(index, compass_material(material_name))
    extent = mesh.get_bounds().box_extent
    dimensions = [round(2 * getattr(extent, axis), 5) for axis in "xyz"]
    if sorted(dimensions) != [0.0, 128.0, 128.0]:
        raise RuntimeError(f"{name} unexpectedly imported at {dimensions}")
    ASSETS.save_loaded_asset(mesh, only_if_is_dirty=False)
    return {"path": mesh.get_path_name(), "dimensions": dimensions, "material_slots": imported_names}


audit = {name: import_mesh(name, materials) for name, materials in SLOTS.items()}
OUT.write_text(json.dumps(audit, indent=2) + "\n", encoding="utf-8")
unreal.log(f"Imported and checked three 1:1 compass meshes. {OUT}")
