"""Import Falcon canopy parts and reuse the original Unreal materials."""

from pathlib import Path

import unreal


def import_parts():
    source = Path(unreal.Paths.project_saved_dir()) / "CanopyAudit" / "Split"
    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    destination = "/Game/Models/Falcon/Canopy"
    hull = assets.load_asset("/Game/Models/Falcon/Falcon")
    cockpit = assets.load_asset("/Game/Models/Cockpits/Falcon/FalconPit")
    results = {}
    for name, original in (("FalconHullOpen", hull), ("FalconCanopy", hull), ("FalconPitOpen", cockpit)):
        options = unreal.FbxImportUI()
        options.import_as_skeletal = False
        options.import_materials = False
        options.import_textures = False
        options.automated_import_should_detect_type = False
        options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
        settings = options.static_mesh_import_data
        settings.auto_generate_collision = False
        settings.generate_lightmap_u_vs = False
        settings.combine_meshes = True
        settings.transform_vertex_to_absolute = True
        settings.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
        task = unreal.AssetImportTask()
        task.filename = str(source / (name + ".fbx"))
        task.destination_path = destination
        task.destination_name = name
        task.automated = True
        task.replace_existing = True
        task.replace_existing_settings = True
        task.options = options
        task.factory = unreal.FbxFactory()
        tools.import_asset_tasks([task])
        mesh = assets.load_asset(f"{destination}/{name}")
        assert isinstance(mesh, unreal.StaticMesh), name

        originals = {}
        for slot in original.get_editor_property("static_materials"):
            material = slot.get_editor_property("material_interface")
            if material:
                originals[str(slot.get_editor_property("material_slot_name")).lower()] = material
                originals[material.get_name().lower()] = material
        for index, slot in enumerate(mesh.get_editor_property("static_materials")):
            key = str(slot.get_editor_property("material_slot_name")).lower()
            assert key in originals, (name, key, sorted(originals))
            mesh.set_material(index, originals[key])
        assert assets.save_loaded_asset(mesh)
        results[name] = mesh

    stock = hull.get_bounds()
    fixed = results["FalconHullOpen"].get_bounds()
    assert (stock.origin - fixed.origin).length() < .1, (stock, fixed)
    assert (stock.box_extent - fixed.box_extent).length() < .1, (stock, fixed)
    glass = results["FalconCanopy"].get_bounds()
    unreal.log(f"FALCON_CANOPY_IMPORTED glass center={glass.origin} extent={glass.box_extent}")


import_parts()
