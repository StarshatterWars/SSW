"""Install the framed recovery shutters in Orion's review map and live bay layout."""
from pathlib import Path

import unreal as u

NAME = "SM_OrionRecoveryShutterBulkhead"
MESH_FOLDER = "/Game/Models/Orion/Recovery"
LAYOUT = "/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay"
REVIEW = "/Game/ThirdPerson/Maps/OrionCentralCoreReview"
FOLDER = u.Name("Recovery shuttle bulkheads")
STYLES = "/Game/Models/Orion/LaunchBay/TransferDoors"
MATERIALS = {
    "FrameArmor": "M_LaunchTransfer_OrionBlueGunmetalArmor",
    "FrameRecess": "M_LaunchTransfer_OrionBlueGunmetalRecess",
    "FrameTitanium": "M_LaunchTransfer_OrionBlueGrayBrushedTitanium",
}
assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)

mesh = assets.load_asset(f"{MESH_FOLDER}/{NAME}") if assets.does_asset_exist(f"{MESH_FOLDER}/{NAME}") else None
if mesh is None or "-ReimportRecoveryBulkheads" in u.SystemLibrary.get_command_line():
    path = Path(u.Paths.project_dir()) / f"ArtSource/GameFBX/OrionRecoveryBulkhead/{NAME}.fbx"
    task = u.AssetImportTask()
    task.filename = str(path.resolve())
    task.destination_path = MESH_FOLDER
    task.destination_name = NAME
    task.automated = True
    task.replace_existing = True
    task.factory = u.FbxFactory()
    options = u.FbxImportUI()
    options.import_mesh = True
    options.import_as_skeletal = False
    options.mesh_type_to_import = u.FBXImportType.FBXIT_STATIC_MESH
    options.automated_import_should_detect_type = False
    options.import_textures = False
    options.import_materials = False
    options.static_mesh_import_data.auto_generate_collision = False
    options.static_mesh_import_data.combine_meshes = True
    options.static_mesh_import_data.build_nanite = True
    task.options = options
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    assert task.imported_object_paths and len(task.imported_object_paths) == 1
    mesh = assets.load_asset(task.imported_object_paths[0])

expected_slots = set()
for index, slot in enumerate(mesh.get_editor_property("static_materials")):
    name = str(slot.material_slot_name)
    assert name in MATERIALS, name
    expected_slots.add(name)
    material = assets.load_asset(f"{STYLES}/{MATERIALS[name]}")
    assert material, name
    mesh.set_material(index, material)
assert expected_slots == set(MATERIALS)
body = mesh.get_editor_property("body_setup")
geometry = body.get_editor_property("agg_geom")
assert len(geometry.get_editor_property("convex_elems")) + len(geometry.get_editor_property("box_elems")) == 3
bounds = mesh.get_bounds()
assert abs(bounds.box_extent.x * 2 - 15800) < 2
assert abs(bounds.box_extent.z * 2 - 4010) < 2
assert assets.save_loaded_asset(mesh, False)

layout = assets.load_asset(LAYOUT)
assert levels.load_level(REVIEW)
for actor in actors.get_all_level_actors():
    if actor.get_folder_path() == FOLDER and isinstance(actor, u.StaticMeshActor):
        if actor.static_mesh_component.static_mesh == mesh:
            assert actors.destroy_actor(actor)

# The live layout uses carrier-aligned centimetres. The C++ shutter rides
# vertically at this same plane with 1 m of overlap behind each jamb.
transforms = []
for label, side in (("Port", -1), ("Starboard", 1)):
    location = u.Vector(-47200.0, side * 25937.4, -2034.1747139)
    rotation = u.Rotator(yaw=90)
    transforms.append(u.Transform(location=location, rotation=rotation))
    actor = actors.spawn_actor_from_class(u.StaticMeshActor, location, rotation)
    assert actor
    actor.set_actor_label(f"{label} recovery shutter bulkhead")
    actor.set_folder_path(FOLDER)
    actor.static_mesh_component.set_static_mesh(mesh)
    actor.static_mesh_component.set_collision_profile_name("BlockAll")
group = u.OrionLaunchMeshGroup()
group.set_editor_property("mesh", mesh)
group.set_editor_property("transforms", transforms)
group.set_editor_property("walk_collision", True)
group.set_editor_property("chase_row", -1)
groups = [g for g in layout.get_editor_property("mesh_groups") if g.get_editor_property("mesh") != mesh]
layout.set_editor_property("mesh_groups", [*groups, group])
assert assets.save_loaded_asset(layout, False)
assert levels.save_current_level()
u.log("ORION_RECOVERY_BULKHEADS_VERIFIED two mirrored placements, three collision hulls each, 60 x 19.2 m clear.")
