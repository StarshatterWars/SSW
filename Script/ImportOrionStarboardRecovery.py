"""Import the cut live hull and independent starboard recovery door meshes."""
from pathlib import Path

import unreal

assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
source = Path(unreal.Paths.project_dir()).resolve() / "ArtSource/Assets/Orion/Recovery"
target = "/Game/Models/Orion/Recovery"
bulkhead = "/Game/Models/Orion/Bulkhead"
materials = {
    "OrionHullStarboardRecovery": f"{bulkhead}/SM_Orion_Hull_DoorCut",
    "OrionRecoveryStarboardTransferDoor1": f"{bulkhead}/SM_Orion_BayDoor_PositiveX",
    "OrionRecoveryStarboardTransferDoor2": f"{bulkhead}/SM_Orion_BayDoor_PositiveX",
    "OrionRecoveryStarboardPersonnelDoor1": None,
    "OrionRecoveryStarboardPersonnelDoor2": None,
}
for name, reference in materials.items():
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_as_skeletal = False
    options.import_materials = False
    options.import_textures = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    options.automated_import_should_detect_type = False
    options.static_mesh_import_data.auto_generate_collision = False
    options.static_mesh_import_data.generate_lightmap_u_vs = False
    options.static_mesh_import_data.combine_meshes = True
    options.static_mesh_import_data.build_nanite = name.startswith("OrionHull")
    task = unreal.AssetImportTask()
    task.filename = str(source / (name + ".fbx"))
    task.destination_path = target
    task.destination_name = "SM_" + name
    task.factory = unreal.FbxFactory()
    task.options = options
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    assert task.imported_object_paths, name
    mesh = assets.load_asset(task.imported_object_paths[0])
    donor = assets.load_asset(reference) if reference else None
    if donor:
        assert len(mesh.static_materials) == len(donor.static_materials), name
        for index in range(len(donor.static_materials)):
            mesh.set_material(index, donor.get_material(index))
    else:
        mesh.set_material(0, assets.load_asset("/Game/Models/Orion/Hull.Hull"))
    assert assets.save_loaded_asset(mesh), name
    unreal.log(f"ORION_STARBOARD_IMPORT {name}: {mesh.get_bounds()}")
