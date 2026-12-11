"""Fit the Terellian transport cabin and converted Cockpit 6 controls inside Zodiac."""
import json
import math
from pathlib import Path
import sys

import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

SOURCE = Path(sys.argv[sys.argv.index("--") + 1])
DESTINATION = Path(__file__).resolve().parent
sys.path.insert(0, str(Path.home() / ".codex/skills/blender-modeler/scripts"))
import modelkit as kit

bpy.ops.wm.read_factory_settings(use_empty=True)


def read_fbx(path):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.fbx(filepath=str(path))
    additions = set(bpy.data.objects) - before
    mesh = max((o for o in additions if o.type == "MESH" and not o.name.startswith("UCX")),
               key=lambda o: len(o.data.polygons))
    to_world = mesh.matrix_world.copy()
    mesh.parent = None
    mesh.matrix_world = Matrix.Identity(4)
    mesh.data.transform(to_world)
    for helper in additions - {mesh}:
        bpy.data.objects.remove(helper, do_unlink=True)
    return mesh


hull = read_fbx(SOURCE / "ZodiacLiveHull.fbx")
vertices = [vertex.co.copy() for vertex in hull.data.vertices]
tree = BVHTree.FromPolygons(vertices, [list(face.vertices) for face in hull.data.polygons])
hull.name = "REF Zodiac exterior"
hull.hide_set(True)
hull.hide_render = True

steel = kit.material("TerellianGunmetal", (.095, .142, .188), .36, .76)
titanium = kit.material("TerellianSatinTitanium", (.26, .33, .39), .32, .8)
deck = kit.material("TerellianNonSlipDeck", (.045, .059, .071), .72, .25)
blue = kit.material("TerellianFlightBlue", (.065, .15, .28), .66, .07)
amber = kit.material("TerellianSafetyAmber", (.69, .32, .06), .38, .27)
display = kit.material("TerellianInstrumentBlue", (.035, .21, .28), .32, .12)
display.node_tree.nodes.get("Principled BSDF").inputs["Emission Color"].default_value = (.04, .38, .56, 1)
display.node_tree.nodes.get("Principled BSDF").inputs["Emission Strength"].default_value = .8

parts = []


def panel(name, dimensions, location, material, bevel=.009, rotation=(0, 0, 0)):
    obj = kit.box(name, dimensions, location, rotation)
    kit.finish(obj, bevel=bevel, segments=2)
    obj.data.materials.append(material)
    parts.append(obj)
    return obj


def cylinder(name, radius, height, location, material):
    obj = kit.cylinder(name, radius, height, location, segments=16)
    kit.finish(obj, bevel=.004, segments=2)
    obj.data.materials.append(material)
    parts.append(obj)


def fit_donor(name, location, factor, rotation=0.):
    obj = read_fbx(SOURCE / (name + ".fbx"))
    lo = Vector(tuple(min(vertex.co[i] for vertex in obj.data.vertices) for i in range(3)))
    hi = Vector(tuple(max(vertex.co[i] for vertex in obj.data.vertices) for i in range(3)))
    obj.data.transform(Matrix.Translation(Vector(location)) @ Matrix.Rotation(math.radians(rotation), 4, "Z")
                       @ Matrix.Scale(factor, 4) @ Matrix.Translation(-(lo+hi)/2))
    for index, item in enumerate(obj.data.materials):
        obj.data.materials[index] = display if "Screen" in item.name else titanium
    obj.name = "Terellian " + name
    parts.append(obj)


# Forward, mid-cabin, and aft floor plates follow the taper of the exterior.
panel("Flight deck", (.44, .97, .037), (0, -1.455, -.13), deck, .004)
panel("Passenger deck", (.78, 2.975, .040), (0, .5175, -.13), deck, .004)
panel("Aft vestibule", (.48, .47, .032), (0, 2.24, -.082), deck, .004)
panel("Tapered threshold", (.43, .24, .027), (0, 2.006, -.105), titanium, .003, rotation=(11,0,0))
for side in (-1, 1):
    panel("Aisle edge", (.022, 2.94, .012), (side*.164, .515, -.106), titanium, .002)
    panel("Lower side liner", (.041, 2.76, .20), (side*.411, .55, -.011), steel, .006)
    panel("Passenger rail", (.047, 2.70, .045), (side*.385, .57, .111), titanium)
    panel("Service channel", (.075, 2.56, .055), (side*.338, .62, .351), steel)
    for y in (-.52, .58, 1.68):
        panel("Channel cover", (.143, .078, .075), (side*.313, y, .323), titanium)
        panel("Liner rib", (.055, .051, .284), (side*.352, y, .217), steel, .005)

for y in (-.55, .10, .75, 1.4):
    panel("Ceiling dome reinforcement", (.54, .05, .047), (0, y, .391), steel)
    panel("Recessed aisle luminaire", (.146, .033, .014), (0, y, .365), display, .003)

for index in range(6):
    y = -.49 + .375*index
    for side in (-1, 1):
        x = side*.291
        panel("Passenger floor mount", (.175, .197, .032), (x, y, -.103), titanium, .004)
        panel("Passenger pedestal", (.12, .13, .067), (x, y, -.056), steel)
        panel("Passenger seat pan", (.205, .192, .043), (x, y, -.006), blue, .018)
        panel("Passenger seat shell", (.200, .042, .178), (x, y+.079, .075), steel, .016,
              rotation=(7, 0, 0))
        panel("Passenger back pad", (.162, .031, .142), (x, y+.05, .083), blue, .014,
              rotation=(7, 0, 0))
        panel("Harness buckle", (.031, .024, .025), (x, y-.037, .023), amber, .004)

# The pack supplies the instrument faces, sticks, and throttle. A narrower
# integrated glareshield and swivel pedestal are specific to this hull.
panel("Forward console foot", (.30, .43, .104), (0, -1.94, -.063), steel)
panel("Instrument housing", (.46, .34, .115), (0, -1.995, .051), steel, .023)
panel("Glareshield", (.454, .183, .039), (0, -2.07, .114), titanium, .015)
fit_donor("CentralDisplay", (0, -2.035, .130), .22)
for side, name in ((-1, "RightDisplay"), (1, "LeftDisplay")):
    fit_donor(name, (side*.146, -1.969, .121), .185, -side*13)
for side, name in ((-1, "Cockpit6_JoystickRight"), (1, "Cockpit6_ThrottleLeft")):
    panel("Control shoulder", (.066,.126,.052), (side*.166, -1.83, .049), steel)
    fit_donor(name, (side*.166, -1.83, .088), .30)

cylinder("Pilot swivel floor flange", .089, .033, (0, -1.46, -.105), titanium)
cylinder("Pilot swivel bearing", .059, .064, (0, -1.46, -.060), steel)
panel("Pilot cushion", (.195, .189, .047), (0, -1.46, -.006), blue, .021)
panel("Pilot back shell", (.194,.045,.219), (0,-1.385,.095), steel,.018,rotation=(10,0,0))
panel("Pilot lumbar pad", (.158,.029,.166), (0,-1.425,.101), blue,.016,rotation=(10,0,0))
for side in (-1,1):
    panel("Pilot elbow rest", (.025,.098,.022), (side*.101,-1.47,.067), titanium,.005)

for side in (-1, 1):
    panel("Aft transfer frame", (.050,.067,.353), (side*.228,2.405,.087), titanium)
    panel("Aft marker", (.014,.011,.132), (side*.218,2.367,.084), amber,.003)
panel("Rear hatch header", (.48,.067,.046), (0,2.405,.28), titanium)
panel("Rear hatch", (.380,.036,.324), (0,2.444,.103), steel,.021)
panel("Rear hatch handhold", (.095,.019,.039), (0,2.417,.143), titanium,.007)

# Verify each oriented mesh vertex has hull above and below its footprint.
bpy.context.view_layer.update()
violations = []
for part in parts:
    for vertex in part.data.vertices:
        p = part.matrix_world @ vertex.co
        bottom = tree.ray_cast(Vector((p.x,p.y,-3)),Vector((0,0,1)))[0]
        top = tree.ray_cast(Vector((p.x,p.y,3)),Vector((0,0,-1)))[0]
        if bottom is None or top is None or p.z < bottom.z-.008 or p.z > top.z+.008:
            violations.append((part.name, tuple(round(value,3) for value in p)))
            break
(SOURCE/"fit_report.json").write_text(json.dumps({"part_count":len(parts),"outside_hull":violations},indent=2))
assert not violations, violations

bpy.ops.wm.save_as_mainfile(filepath=str(DESTINATION/"Zodiac-Terellian-Cabin.blend"))
bpy.ops.object.select_all(action="DESELECT")
for part in parts:
    part.select_set(True)
bpy.context.view_layer.objects.active = parts[0]
bpy.ops.object.convert(target="MESH")
bpy.ops.object.join()
interior = bpy.context.object
interior.name = "SM_ZodiacTerellianCabin"
# Rebuild the joined mesh UVs so beveled faces and converted donor parts have valid tangents.
bpy.ops.object.mode_set(mode="EDIT")
bpy.ops.mesh.select_all(action="SELECT")
bpy.ops.uv.smart_project(island_margin=.003)
bpy.ops.object.mode_set(mode="OBJECT")
bpy.context.scene.cursor.location = (0, 0, 0)
bpy.ops.object.origin_set(type="ORIGIN_CURSOR")
bpy.ops.export_scene.fbx(filepath=str(DESTINATION/"SM_ZodiacTerellianCabin.fbx"),
    use_selection=True, add_leaf_bones=False, bake_anim=False, mesh_smooth_type="FACE")
