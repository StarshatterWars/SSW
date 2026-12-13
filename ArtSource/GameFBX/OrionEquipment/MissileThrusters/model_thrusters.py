"""Build original visual thruster inserts for the fictional SSW projectile meshes."""
from pathlib import Path
from math import pi, cos, sin
import bpy

OUT = Path(__file__).resolve().parent
# Blender coordinates measured from the Unreal FBX exports.
TAILS = {
    "Archer": (.7739, .040, 8),
    "Javelin": (.7739, .040, 12),
    "Hammer": (.7505, .072, 12),
    "Harpoon": (.8233, .040, 10),
    "Vector": (.8233, .040, 16),
    "Rocket": (.4392, .040, 8),
    "Torpedo": (1.0994, .209, 20),
    "SAM": (.00034, .040, 12),
}

def material(name, rgb, metallic):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*rgb, 1)
    mat.use_nodes = True
    shader = mat.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = mat.diffuse_color
    shader.inputs["Metallic"].default_value = metallic
    shader.inputs["Roughness"].default_value = .37
    return mat

for variant, (tail, radius, segments) in TAILS.items():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    mats = [
        material("Titanium Collar", (.25, .31, .35), .85),
        material("Graphite Recess", (.015, .022, .031), .35),
        material("Blue Steel", (.06, .14, .22), .66),
    ]
    # The dark recess closes beyond the original end cap so it stays readable.
    profile = [(0, .99), (.18, 1.05), (.35, 1.05), (.53, .92),
               (.55, .73), (.19, .55), (.10, .36), (.08, .03)]
    aft = -1 if variant == "SAM" else 1
    vertices = [
        (radius*r*cos(2*pi*i/segments), tail+aft*radius*y, radius*r*sin(2*pi*i/segments))
        for y, r in profile for i in range(segments)
    ]
    faces = []
    for row in range(len(profile)-1):
        for i in range(segments):
            a = row*segments+i
            b = row*segments+(i+1)%segments
            faces.append((a,b,b+segments,a+segments))
    faces.append(tuple(range(len(vertices)-segments, len(vertices))))
    mesh = bpy.data.meshes.new(f"{variant} Visual Thruster")
    mesh.from_pydata(vertices,[],faces)
    mesh.update()
    for mat in mats:
        mesh.materials.append(mat)
    for face in mesh.polygons:
        row = face.index // segments
        face.material_index = 1 if row >= 4 else (2 if row == 1 else 0)
    obj = bpy.data.objects.new(f"SM_Orion{variant}Thruster", mesh)
    bpy.context.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.normals_make_consistent(inside=False)
    bpy.ops.object.mode_set(mode="OBJECT")
    bpy.ops.export_scene.fbx(filepath=str(OUT / (obj.name + ".fbx")), use_selection=True,
                             mesh_smooth_type="FACE")

