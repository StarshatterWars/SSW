"""Build the Orion window lights and machinery facilities as reusable FBX modules."""
from pathlib import Path
import bpy

OUTPUT = Path(__file__).resolve().parents[1] / "ArtSource/Assets/Orion/LaunchBay"
OUTPUT.mkdir(parents=True, exist_ok=True)


def material(name, color):
    result = bpy.data.materials.new(name)
    result.diffuse_color = (*color, 1)
    return result


def box(name, center, size, surface, bevel=.015):
    bpy.ops.mesh.primitive_cube_add(size=1, location=center)
    obj = bpy.context.object
    obj.name = name
    obj.scale = size
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    obj.data.materials.append(surface)
    modifier = obj.modifiers.new("Machined edges", "BEVEL")
    modifier.width = bevel
    modifier.segments = 2
    bpy.ops.object.modifier_apply(modifier=modifier.name)
    return obj


def export(name, parts):
    bpy.ops.object.select_all(action="DESELECT")
    for part in parts:
        part.select_set(True)
    root = parts[0]
    bpy.context.view_layer.objects.active = root
    bpy.ops.object.join()
    root.name = name
    bpy.context.scene.cursor.location = (0, 0, 0)
    bpy.ops.object.origin_set(type="ORIGIN_CURSOR")
    bpy.context.scene.unit_settings.system = "METRIC"
    assert all(poly.area > 0 for poly in root.data.polygons)
    bpy.ops.export_scene.fbx(filepath=str(OUTPUT / (name + ".fbx")),
                             use_selection=True, object_types={"MESH"}, add_leaf_bones=False,
                             bake_anim=False, apply_unit_scale=True, mesh_smooth_type="FACE")
    print("ORION_MODULE", name, tuple(round(x, 3) for x in root.dimensions),
          [surface.name for surface in root.data.materials])


steel = material("Island_Steel_Housing", (.12, .15, .17))
lens = material("Island_Alert_Diffuser", (.72, .8, .9))
trim = material("Island_Machinery_Trim", (.27, .32, .36))
bar = [box("Inset diffuser", (0, .10, 0), (8.96, .06, .13), lens, .008),
       box("Light rail housing", (0, 0, 0), (9.6, .22, .28), steel)]
for end in (-4.63, 4.63):
    bar.append(box("Service end cap", (end, .035, 0), (.22, .21, .31), steel))
for position in (-3.2, 0, 3.2):
    bar.append(box("Diffuser retainer", (position, .129, 0), (.045, .032, .15), steel, .004))
export("OrionIslandWindowLightBar", bar)

cabinet = [box("Cabinet shell", (0, 0, .02), (4.96, 1.35, 1.87), steel, .035),
           box("Cabinet plinth", (0, 0, -.93), (5, 1.42, .14), trim)]
for panel in (-1.6, 0, 1.6):
    cabinet.append(box("Service access panel", (panel, .688, .14), (1.53, .075, 1.39), trim))
    for vent in (-.3, -.17, -.04, .09, .22, .35):
        cabinet.append(box("Vent blade", (panel, .726, vent), (1.10, .035, .062), steel, .005))
    cabinet.append(box("Recessed handle", (panel+.56, .74, .62), (.11, .075, .10), steel))
export("OrionIslandMachineryCabinet", cabinet)


# One repeating hull section, with a physical aperture for its inset glazing.
from math import sqrt
from mathutils import Vector
from mathutils.bvhtree import BVHTree

shell_width, shell_height = 9.925, 4.50*sqrt(2)
pane_width, pane_height = 8.98, 3.30*sqrt(2)
rail = (shell_height-pane_height)/2
jamb = (shell_width-pane_width)/2
shell = []
for sign in (-1, 1):
    shell.append(box("Window aperture rail", (0, 0, sign*(pane_height+rail)/2),
                     (shell_width, .32, rail), steel))
    shell.append(box("Window aperture jamb", (sign*(pane_width+jamb)/2, 0, 0),
                     (jamb, .32, pane_height+.04), steel))
export("OrionIslandWindowShell", shell)
obj = bpy.context.object
uv = obj.data.uv_layers.active
for poly in obj.data.polygons:
    axis = max(range(3), key=lambda index: abs(poly.normal[index]))
    u, v = ((1, 2), (0, 2), (0, 1))[axis]
    for loop in poly.loop_indices:
        position = obj.data.vertices[obj.data.loops[loop].vertex_index].co
        uv.data[loop].uv = (position[u]/2.0, position[v]/2.0)
tree = BVHTree.FromPolygons([v.co for v in obj.data.vertices],
                            [face.vertices[:] for face in obj.data.polygons])
for point, should_hit in (((0,-1,0), False), ((4.7,-1,0), True), ((0,-1,2.9), True)):
    hit = tree.ray_cast(Vector(point), Vector((0,1,0)), 2)[0]
    assert (hit is not None) == should_hit
bpy.ops.export_scene.fbx(filepath=str(OUTPUT / "OrionIslandWindowShell.fbx"),
                         use_selection=True, object_types={"MESH"}, add_leaf_bones=False,
                         bake_anim=False, apply_unit_scale=True, mesh_smooth_type="FACE")
print("ORION_WINDOW_SHELL verified open pane, solid jamb and solid header")
