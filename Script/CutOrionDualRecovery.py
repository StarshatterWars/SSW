"""Run in Blender against the launch-door-cut Orion FBX."""
from pathlib import Path

import bmesh
import bpy
from mathutils import Vector

root = Path(__file__).resolve().parents[1]
source = root / "Saved/Phase6/OrionBayDoorDraft/Resize_Orion_Hull_DoorCut_Draft.fbx"
destination = root / "ArtSource/Assets/Orion/Recovery/OrionHullDualRecovery.fbx"
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(source))
hull, = [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]
mesh = bmesh.new()
mesh.from_mesh(hull.data)
frame = hull.matrix_world.copy()
inverse = frame.inverted()

def remove_within(low, high, predicate):
    for axis in range(3):
        direction = Vector(tuple(float(i == axis) for i in range(3)))
        for bound in (low[axis], high[axis]):
            bmesh.ops.bisect_plane(
                mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces], dist=1e-6,
                plane_co=inverse @ (direction * bound),
                plane_no=frame.to_3x3().transposed() @ direction)

    def matches(face):
        center = frame @ face.calc_center_median()
        return (all(low[i] - 1e-5 <= center[i] <= high[i] + 1e-5 for i in range(3))
                and predicate(face))

    removed = [face for face in mesh.faces if matches(face)]
    assert removed, (low, high)
    print("Removed", len(removed), "face fragments within", low, high)
    bmesh.ops.delete(mesh, geom=removed, context="FACES")
    assert not any(matches(face) for face in mesh.faces)


# Cut the two mirrored legacy bulkheads and the overlapping deck finishes.
normal_frame = inverse.to_3x3().transposed()
for wall_x, floor_x in (((2.167, 3.373), (1.955, 3.585)),
                        ((-3.373, -2.167), (-3.585, -1.955))):
    remove_within((wall_x[0], 3.375, -0.216), (wall_x[1], 4.013, 0.148),
                  lambda face: True)
    remove_within((floor_x[0], 3.985, -0.280), (floor_x[1], 6.345, -0.190),
                  lambda face: face.material_index == 1
                  and (normal_frame @ face.normal).normalized().z > 0.8)

mesh.to_mesh(hull.data)
mesh.free()
hull.select_set(True)
bpy.context.view_layer.objects.active = hull
bpy.ops.export_scene.fbx(filepath=str(destination), use_selection=True, object_types={"MESH"},
                         add_leaf_bones=False, bake_anim=False)
