"""Run in Blender against the launch-door-cut Orion FBX."""
from pathlib import Path

import bmesh
import bpy
from mathutils import Vector

root = Path(__file__).resolve().parents[1]
source = root / "Saved/Phase6/OrionBayDoorDraft/Resize_Orion_Hull_DoorCut_Draft.fbx"
destination = root / "ArtSource/Assets/Orion/Recovery/OrionHullStarboardRecovery.fbx"
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(source))
hull, = [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]
mesh = bmesh.new()
mesh.from_mesh(hull.data)
frame = hull.matrix_world.copy()
inverse = frame.inverted()

# Mesh coordinates are in hundredths of an Orion hull unit in this FBX.
# Cut through the outer and inner legacy walls behind the two fighter leaves.
low = (2.167, 3.375, -0.216)
high = (3.373, 4.013, 0.148)
for axis in range(3):
    direction = Vector(tuple(float(i == axis) for i in range(3)))
    for bound in (low[axis], high[axis]):
        point = inverse @ (direction * bound)
        normal = frame.to_3x3().transposed() @ direction
        bmesh.ops.bisect_plane(mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces],
                             dist=1e-6, plane_co=point, plane_no=normal)

def is_inside(face):
    center = frame @ face.calc_center_median()
    return all(low[i] - 1e-5 <= center[i] <= high[i] + 1e-5 for i in range(3))


removed = [face for face in mesh.faces if is_inside(face)]
assert removed, "The starboard opening missed the legacy bulkhead"
print("Starboard cut:", len(removed), "face fragments")
bmesh.ops.delete(mesh, geom=removed, context="FACES")
assert not any(is_inside(face) for face in mesh.faces)

# The new steel backing spans X 195–359 and Y 398–635 in hull units.
# Trim only the old horizontal hangar finish within that footprint.
floor_low = (1.955, 3.985, -0.280)
floor_high = (3.585, 6.345, -0.190)
for axis in range(3):
    direction = Vector(tuple(float(i == axis) for i in range(3)))
    for bound in (floor_low[axis], floor_high[axis]):
        bmesh.ops.bisect_plane(
            mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces], dist=1e-6,
            plane_co=inverse @ (direction * bound),
            plane_no=frame.to_3x3().transposed() @ direction)
normal_frame = inverse.to_3x3().transposed()
old_floor = []
for face in mesh.faces:
    center = frame @ face.calc_center_median()
    if (face.material_index == 1 and (normal_frame @ face.normal).normalized().z > 0.8
            and all(floor_low[i] <= center[i] <= floor_high[i] for i in range(3))):
        old_floor.append(face)
assert old_floor, "The steel backing footprint missed the legacy floor"
print("Removed overlapping starboard deck finish:", len(old_floor), "face fragments")
bmesh.ops.delete(mesh, geom=old_floor, context="FACES")
mesh.to_mesh(hull.data)
mesh.free()
hull.select_set(True)
bpy.context.view_layer.objects.active = hull
bpy.ops.export_scene.fbx(filepath=str(destination), use_selection=True, object_types={"MESH"},
                         add_leaf_bones=False, bake_anim=False)
