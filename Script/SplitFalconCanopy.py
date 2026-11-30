"""Extract the Falcon's existing canopy and fixed meshes from Unreal FBX exports."""

import argparse
from pathlib import Path
import sys

import bmesh
import bpy


def import_mesh(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(path), use_custom_normals=True)
    mesh, = (obj for obj in bpy.context.scene.objects if obj.type == "MESH")
    return mesh


def copy_faces(source, name, material, keep):
    obj = source.copy()
    obj.data = source.data.copy()
    obj.name = name
    bpy.context.collection.objects.link(obj)
    mesh = bmesh.new()
    try:
        mesh.from_mesh(obj.data)
        remove = [face for face in mesh.faces if (face.material_index == material) != keep]
        bmesh.ops.delete(mesh, geom=remove, context="FACES")
        assert mesh.faces and all(vertex.link_faces for vertex in mesh.verts), name
        mesh.to_mesh(obj.data)
    finally:
        mesh.free()
    return obj


def export_mesh(obj, folder):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.export_scene.fbx(filepath=str(folder / (obj.name + ".fbx")), use_selection=True,
                             object_types={"MESH"}, add_leaf_bones=False, mesh_smooth_type="FACE",
                             use_tspace=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    args.output.mkdir(parents=True, exist_ok=True)

    hull = import_mesh(args.source / "FalconHull.fbx")
    glass = hull.data.materials.find("glass")
    assert glass >= 0
    fixed = copy_faces(hull, "FalconHullOpen", glass, False)
    canopy = copy_faces(hull, "FalconCanopy", glass, True)
    assert len(fixed.data.polygons) + len(canopy.data.polygons) == len(hull.data.polygons)
    for obj in (fixed, canopy):
        export_mesh(obj, args.output)

    cockpit = import_mesh(args.source / "FalconPit.fbx")
    glass = cockpit.data.materials.find("M_FalconCanopy")
    assert glass >= 0
    interior = copy_faces(cockpit, "FalconPitOpen", glass, False)
    expected = sum(face.material_index != glass for face in cockpit.data.polygons)
    assert len(interior.data.polygons) == expected
    export_mesh(interior, args.output)


if __name__ == "__main__":
    main()
