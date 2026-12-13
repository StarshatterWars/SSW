"""Extract independent port door meshes while preserving the hull pivot."""
from pathlib import Path

import bpy

folder = Path(__file__).resolve().parents[1] / "ArtSource/Assets/Orion/Recovery"
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.scene.unit_settings.system = "METRIC"
bpy.ops.import_scene.fbx(filepath=str(folder / "OrionRecoveryPortDoors.fbx"))
meshes = [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]
personnel = sorted(obj.name for obj in meshes if "automatic personnel slider" in obj.name)
assert len(personnel) == 2, [obj.name for obj in meshes]
for label, stem in (
    ("closed transfer door leaf 1", "TransferDoor1"),
    ("closed transfer door leaf 2", "TransferDoor2"),
    (personnel[0], "PersonnelDoor1"),
    (personnel[1], "PersonnelDoor2"),
):
    door, = [obj for obj in meshes if label in obj.name]
    bpy.ops.object.select_all(action="DESELECT")
    door.select_set(True)
    bpy.context.view_layer.objects.active = door
    door.data = door.data.copy()
    # Bake the reviewed transform at the same shared origin as the bay shell.
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bpy.ops.export_scene.fbx(filepath=str(folder / f"OrionRecoveryPort{stem}.fbx"),
                             use_selection=True, object_types={"MESH"}, bake_anim=False)
