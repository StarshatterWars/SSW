"""Build the Baikal medical bay cassette against shipped Baikal and Jackal meshes."""
from pathlib import Path
import sys
from mathutils import Vector
from mathutils.bvhtree import BVHTree
import bpy

sys.path.insert(0, r"C:/Users/Carlo/.codex/skills/blender-modeler/scripts")
import modelkit as mk

out = Path(__file__).resolve().parent
qa = Path("D:/SSW/Saved/MedicalFrigateQA")
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(qa / "Baikal.fbx"))
hull = next(o for o in bpy.context.scene.objects if o.name == "Baikal")
for obj in bpy.context.scene.objects:
    if obj != hull:
        obj.hide_render = True
        obj.hide_set(True)

before = set(bpy.context.scene.objects)
bpy.ops.import_scene.fbx(filepath=str(qa / "Jackal.fbx"))
craft = next(o for o in set(bpy.context.scene.objects) - before if o.name == "Jackal")
for obj in set(bpy.context.scene.objects) - before - {craft}:
    obj.hide_render = True
    obj.hide_set(True)

points = [craft.matrix_world @ v.co for v in craft.data.vertices]
low = Vector(tuple(min(v[i] for v in points) for i in range(3)))
high = Vector(tuple(max(v[i] for v in points) for i in range(3)))
ratio = .275 / 1.6  # Catalog Jackal scale relative to the host frigate.
size = (high - low) * ratio
center = (high + low) / 2
opening = Vector((.74, 1.33, .29))
assert all(opening[i] > size[i] for i in range(3)), (opening, size)
print("JACKAL BAY CLEARANCE IN BAIKAL MESH SPACE", tuple(opening - size))
tree = BVHTree.FromObject(hull, bpy.context.evaluated_depsgraph_get())
hull_inverse = hull.matrix_world.inverted()
hull_mat = mk.material("BaikalArmor", (.14, .18, .20), metallic=.70, roughness=.41)
trim = mk.material("BaikalTrim", (.32, .39, .42), metallic=.68, roughness=.34)
liner = mk.material("BayLiner", (.048, .061, .065), metallic=.32, roughness=.66)
marker = mk.material("ApproachMarker", (.72, .29, .065), metallic=.30, roughness=.35)
preview = mk.material("JackalPreview", (.34, .36, .30), metallic=.32, roughness=.42)
parts = []
berths = []

def box(name, position, dimensions, material, edge=.012):
    part = mk.box(name, dimensions, location=position)
    mk.finish(part, bevel=edge)
    part.data.materials.append(material)
    parts.append(part)
    return part

def fairing(x, y):
    vertices = []
    # Flare into the existing hull, then taper to the two bay mouths.
    for z, half_width, half_length, cut in (
        (-.43, .32, .93, .16), (-.66, .47, .93, .22),
        (-.99, .435, .797, .12), (-1.205, .416, .714, .036),
    ):
        ring = [
            (-half_width+cut,-half_length),(half_width-cut,-half_length),
            (half_width,-half_length+cut),(half_width,half_length-cut),
            (half_width-cut,half_length),(-half_width+cut,half_length),
            (-half_width,half_length-cut),(-half_width,-half_length+cut),
        ]
        vertices.extend((x+u,y+v,z) for u,v in ring)
    faces = [tuple(range(8)), tuple(reversed(range(24,32)))]
    for row in range(3):
        for i in range(8):
            a = row*8+i
            b = row*8+(i+1)%8
            faces.append((a,a+8,b+8,b))
    mesh = bpy.data.meshes.new("Bay fairing")
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    obj = bpy.data.objects.new("Tapered hull fairing", mesh)
    bpy.context.collection.objects.link(obj)
    obj.data.materials.append(hull_mat)
    mk.finish(obj, bevel=.019)
    parts.append(obj)

for side, x in (("Port", -.423), ("Starboard", .423)):
    y = 1.04
    berth_center = Vector((x, y, -1.27))
    berths.append((side, berth_center))
    for lateral in (-size.x/2, 0, size.x/2):
        for step in range(29):
            probe = Vector((x+lateral, y-size.y/2+step*.2, -3))
            hit, _, _, _ = tree.ray_cast(
                hull_inverse @ probe, hull_inverse.to_3x3() @ Vector((0,0,1)))
            assert hit is None or (hull.matrix_world @ hit).z > berth_center.z + size.z/2, (
                side, "launch envelope intersects hull", probe)
    fairing(x, y)
    for off in (-.39, .39):
        box(f"{side} hangar side liner", (x+off,y,-1.25), (.04,1.44,.32), liner, .007)
        box(f"{side} hatch guide", (x+off,y,-1.423), (.048,1.45,.032), trim, .005)
    for end in (-.69,.69):
        if end < 0:
            box(f"{side} rear stop", (x,y+end,-1.25), (.74,.05,.32), hull_mat)
        else:
            box(f"{side} forward header", (x,y+end,-1.125), (.74,.05,.09), hull_mat)
        for lamp_x in (-.27,0,.27):
            lamp_z = -1.419 if end < 0 else -1.166
            box(f"{side} approach marker", (x+lamp_x,y+end,lamp_z), (.11,.052,.025), marker,.004)
    for rail_x in (-.235,.235):
        box(f"{side} retention rail", (x+rail_x,y,-1.198), (.034,1.14,.028), trim,.005)
    instance = craft.copy()
    instance.data = craft.data.copy()
    bpy.context.collection.objects.link(instance)
    instance.name = side + " fit reference - Jackal"
    pose = craft.matrix_world.copy()
    for i in range(3):
        for j in range(3):
            pose[i][j] *= ratio
    pose.translation = berth_center + (craft.matrix_world.translation - center) * ratio
    instance.matrix_world = pose
    instance.data.materials.clear()
    instance.data.materials.append(preview)
craft.hide_render = True
craft.hide_set(True)

bpy.ops.object.select_all(action="DESELECT")
for part in parts:
    part.select_set(True)
    bpy.context.view_layer.objects.active = part
    for mod in list(part.modifiers):
        bpy.ops.object.modifier_apply(modifier=mod.name)
bpy.context.view_layer.objects.active = parts[0]
bpy.ops.object.join()
pod = bpy.context.object
pod.name = "SM_BaikalMedicalAmbulanceBays"
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
for side, center in berths:
    socket = bpy.data.objects.new("SOCKET_Ambulance_" + side, None)
    bpy.context.collection.objects.link(socket)
    socket.parent = pod
    socket.location = center
    socket.select_set(True)
bpy.ops.export_scene.fbx(filepath=str(out / (pod.name + ".fbx")), use_selection=True,
                         object_types={"MESH","EMPTY"}, mesh_smooth_type="FACE")

scene = bpy.context.scene
scene.render.engine = "BLENDER_WORKBENCH"
shade = scene.display.shading
shade.light = "STUDIO"
shade.color_type = "MATERIAL"
shade.show_cavity = True
shade.cavity_type = "BOTH"
scene.render.resolution_x = 1100
scene.render.resolution_y = 700
scene.render.resolution_percentage = 100
for label, eye, aim, zoom in (
    ("Approach", (7, -8, -6), (0, 1.2, -.5), 12),
    ("Berths", (3, -.1, -5), (0, 1.04, -1.24), 3.2),
):
    bpy.ops.object.camera_add(location=eye)
    cam = bpy.context.object
    cam.rotation_euler = (Vector(aim)-cam.location).to_track_quat("-Z","Y").to_euler()
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = zoom
    scene.camera = cam
    scene.render.filepath = str(qa / ("BaikalMedical_" + label + ".png"))
    bpy.ops.render.render(write_still=True)
bpy.ops.wm.save_as_mainfile(filepath=str(out / "BaikalMedicalAmbulanceBays.blend"))

