"""Adapt the METAVERSE Weapon Center fixtures for the Orion training deck."""
from pathlib import Path

import bpy
from mathutils import Vector

OUT = Path(__file__).resolve().parent
DONORS = Path(r"D:/SSW/Saved/OrionRangeQA/MetaverseDonors")

FIXTURES = (
    ("SM_WEAPON_STAND_Object073", "ArmoryCabinet", "cabinet"),
    ("SM_WEAPON_STAND_GLASS", "ArmoryCabinetGlazing", "glass"),
    ("SM_GUARD_DESK_2", "TrainingGuardStation", "station"),
    ("SM_OBSERVATION_ROOM_Line051", "RangeObservationEnclosure", "structure"),
    ("SM_OBSERVATION_ROOM_Object094", "RangeObservationGlazing", "glass"),
    ("SM_SEPERATOR", "RangeSecurityPartition", "partition"),
    ("SM_BIG_DOOR", "TrainingSecurityHatch", "hatch"),
    ("SM_DOOR_FRAME", "TrainingSecurityHatchFrame", "structure"),
    ("SM_SR_LINE_BASE", "RangeOverheadRail", "rail"),
    ("SM_SR_LINE_CAP", "RangeOverheadRailEnd", "rail"),
    ("SM_SR_TABLE", "RangeFiringBench", "bench"),
)


def alloy(name, rgb):
    result = bpy.data.materials.new(name)
    result.diffuse_color = (*rgb, 1)
    return result


def add_trim(label, location, size, mat):
    bpy.ops.mesh.primitive_cube_add(size=1, location=location)
    obj = bpy.context.object
    obj.name = label
    obj.dimensions = size
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    obj.data.materials.append(mat)
    bevel = obj.modifiers.new("Machined edges", "BEVEL")
    bevel.width = 0.005
    bevel.segments = 3
    obj.modifiers.new("Face normals", "WEIGHTED_NORMAL")
    return obj


bpy.ops.wm.read_factory_settings(use_empty=True)
gunmetal = alloy("OrionGunmetal", (0.075, 0.105, 0.14))
titanium = alloy("OrionTitanium", (0.28, 0.34, 0.39))
blue = alloy("OrionArmorBlue", (0.035, 0.12, 0.23))
amber = alloy("OrionCaution", (0.85, 0.37, 0.055))
glass = alloy("OrionProtectedGlazing", (0.14, 0.28, 0.38))

for source, label, kind in FIXTURES:
    bpy.ops.import_scene.fbx(filepath=str(DONORS / (source + ".fbx")))
    parts = [obj for obj in bpy.context.selected_objects if obj.type == "MESH"]
    assert parts, source
    points = [obj.matrix_world @ Vector(corner) for obj in parts for corner in obj.bound_box]
    low = [min(point[i] for point in points) for i in range(3)]
    high = [max(point[i] for point in points) for i in range(3)]
    center = [(a + b) / 2 for a, b in zip(low, high)]
    span = [b - a for a, b in zip(low, high)]
    for obj in parts:
        if not obj.data.materials:
            obj.data.materials.append(glass if kind == "glass" else gunmetal)
        for index, mat in enumerate(obj.data.materials):
            name = mat.name.lower() if mat else ""
            if kind == "glass" or "glass" in name:
                obj.data.materials[index] = glass
            elif any(word in name for word in ("light", "emissive", "screen")):
                obj.data.materials[index] = amber
            elif kind in ("cabinet", "hatch", "station"):
                obj.data.materials[index] = blue
            else:
                obj.data.materials[index] = gunmetal

    if kind == "cabinet":
        # Preserve the original body/glass pivots and bolt the bypass cover to its base.
        parts.append(add_trim("Armory cabinet deck plinth", (center[0], center[1], low[2] + .03),
                              (span[0] + .04, span[1] + .04, .07), titanium))
    elif kind == "station":
        parts.append(add_trim("Guard station deck mounting plate", (center[0], center[1], low[2] + .012),
                              (span[0] + .04, span[1] + .04, .03), titanium))
    elif kind == "bench":
        parts.append(add_trim("Firing bench reinforced edge", (low[0], center[1], center[2]),
                              (.045, span[1], .044), titanium))

    bpy.ops.object.select_all(action="DESELECT")
    for obj in parts:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.export_scene.fbx(filepath=str(OUT / f"SM_Orion{label}.fbx"), use_selection=True,
                             object_types={"MESH"}, mesh_smooth_type="FACE")
    bpy.ops.object.delete()
