"""Fit the Terellian transport cabin and converted Cockpit 6 controls inside Zodiac."""
import json
import math
from pathlib import Path
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

arguments = sys.argv[sys.argv.index("--") + 1:]
SOURCE = Path(arguments[0])
DESTINATION = Path(arguments[1]) if len(arguments) > 1 else Path(__file__).resolve().parent
DESTINATION.mkdir(parents=True, exist_ok=True)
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
roof_armor = kit.material("TerellianRoofArmor", (.24, .29, .34), .56, .65)
deck = kit.material("TerellianNonSlipDeck", (.045, .059, .071), .72, .25)
blue = kit.material("TerellianFlightBlue", (.065, .15, .28), .66, .07)
medical = kit.material("TerellianMedicalRed", (.32, .025, .041), .49, .31)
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

troop_start = len(parts)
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

troop_seats = parts[troop_start:]
del parts[troop_start:]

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

# Line the former canopy on the cabin side. The outer metal skin follows the
# existing hull contour, while the liner gives it thickness and a finished underside.
def roof_height(x, y):
    point = tree.ray_cast(Vector((x, y, 2)), Vector((0, 0, -1)))[0]
    assert point is not None, (x, y)
    return point.z


roof_x = (-.17, -.12, 0., .12, .17)
roof_y = (-2.83, -2.70, -2.56, -2.42, -2.30, -2.24)
section = [(x, y, roof_height(x, y) - .017) for y in roof_y for x in roof_x]
layer_size = len(section)
roof_vertices = section + [(x, y, z - .018) for x, y, z in section]
roof_faces = []
columns = len(roof_x)
for row in range(len(roof_y) - 1):
    for column in range(columns - 1):
        i = row * columns + column
        face = (i, i + 1, i + 1 + columns, i + columns)
        roof_faces.extend((face, tuple(j + layer_size for j in reversed(face))))
rim = [*range(columns), *range(2 * columns - 1, layer_size, columns),
       *range(layer_size - 2, layer_size - columns - 1, -1),
       *range(layer_size - 2 * columns, 0, -columns)]
for a, b in zip(rim, rim[1:] + rim[:1]):
    roof_faces.append((b, a, a + layer_size, b + layer_size))
liner_mesh = bpy.data.meshes.new("Forward roof liner")
liner_mesh.from_pydata(roof_vertices, [], roof_faces)
liner_mesh.update()
liner = bpy.data.objects.new("Forward roof liner", liner_mesh)
bpy.context.collection.objects.link(liner)
liner_mesh.materials.append(steel)
parts.append(liner)

# The aft-facing panel faces are readable from the swivel seat.
for side in (-1, 1):
    x, y = side * .089, -2.42
    top = roof_height(x, y) - .018
    panel("Roof console anchor", (.074, .039, top - .338), (x, y, (.338 + top) / 2), titanium, .004)
    panel("Roof console housing", (.138, .052, .084), (x, y, .312), steel, .009)
    panel("Roof console bezel", (.121, .009, .061), (x, y + .025, .319), titanium, .005)
    panel("Roof system display", (.095, .006, .034), (x, y + .031, .326), display, .003)
    for column in (-1, 0, 1):
        panel("Roof console key", (.016, .010, .009),
              (x + column * .025, y + .030, .292), amber if column == 0 else steel, .002)

cylinder("Pilot swivel floor flange", .089, .033, (0, -1.46, -.105), titanium)
cylinder("Pilot swivel bearing", .059, .064, (0, -1.46, -.060), steel)
seat_start = len(parts)
panel("Pilot cushion", (.195, .189, .047), (0, -1.46, -.006), blue, .021)
panel("Pilot back shell", (.194,.045,.219), (0,-1.385,.095), steel,.018,rotation=(10,0,0))
panel("Pilot lumbar pad", (.158,.029,.166), (0,-1.425,.101), blue,.016,rotation=(10,0,0))
for side in (-1,1):
    panel("Pilot elbow rest", (.025,.098,.022), (side*.101,-1.47,.067), titanium,.005)

seat = parts[seat_start:]
del parts[seat_start:]

for side in (-1, 1):
    panel("Aft transfer frame", (.045,.13,.39), (side*.237,2.463,.115), titanium)
    panel("Aft marker", (.014,.011,.132), (side*.214,2.39,.102), amber,.003)
panel("Rear hatch header", (.51,.13,.045), (0,2.463,.302), titanium)

cabin = parts[:]
parts.clear()
for side in (-1, 1):
    for y in (-.34, .86):
        x = side*.296
        panel("SWACS pedestal", (.135,.221,.17), (x,y,-.026), steel,.012)
        panel("SWACS console", (.173,.227,.086), (x,y,.071), titanium,.012)
        panel("SWACS receiver screen", (.133,.028,.091), (x,y-.064,.136), display,.006,
              rotation=(side*10, 0, 0))
        panel("SWACS inset keys", (.113,.060,.012), (x,y+.040,.118), display,.004)
        panel("Operator mount", (.118,.116,.091), (x,y+.288,-.067), steel,.008)
        panel("Operator cushion", (.186,.166,.040), (x,y+.288,-.001), blue,.015)
        panel("Operator back", (.178,.032,.153), (x,y+.36,.072), blue,.013)
    panel("SWACS equipment rack", (.178,.31,.309), (side*.286,1.67,.045), steel,.009)
    for y in (1.519, 1.549, 1.579):
        panel("Rack status indicators", (.10,.018,.012), (side*.286,y,.198), display,.002)
swacs = parts[:]
parts.clear()

for side in (-1, 1):
    x = side*.286
    panel("Stretcher rail", (.181,1.08,.038), (x,.287,-.083), titanium,.005)
    for y in (-.09,.66):
        panel("Stretcher deck foot", (.117,.077,.087), (x,y,-.060), steel,.006)
        panel("Stretcher latch", (.146,.076,.020), (x,y,.017), amber,.006)
    panel("Stretcher frame", (.185,1.08,.034), (x,.287,.002), steel,.007)
    panel("Washable stretcher pad", (.160,1.031,.045), (x,.287,.037), medical,.016)
    panel("Stretcher headrest", (.137,.118,.037), (x,-.124,.064), blue,.016)
    panel("Wall medical cabinet", (.137,.31,.189), (side*.332,1.56,.068), steel,.009)
    panel("Cabinet inset", (.020,.269,.128), (side*.256,1.56,.080), medical,.007)
    panel("Patient monitor", (.106,.111,.018), (side*.328,1.56,.17), display,.006)
    panel("Medic seat pedestal", (.106,.112,.088), (x,1.12,-.066), titanium,.006)
    panel("Medic seat cushion", (.176,.158,.036), (x,1.12,-.004), blue,.014)
    panel("Medic seat back", (.165,.031,.144), (x,1.204,.067), blue,.014)
ambulance = parts[:]
parts.clear()

# Verify each oriented mesh vertex has hull above and below its footprint.
bpy.context.view_layer.update()
violations = []
for part in cabin + troop_seats + swacs + ambulance + seat:
    for vertex in part.data.vertices:
        p = part.matrix_world @ vertex.co
        bottom = tree.ray_cast(Vector((p.x,p.y,-3)),Vector((0,0,1)))[0]
        top = tree.ray_cast(Vector((p.x,p.y,3)),Vector((0,0,-1)))[0]
        if bottom is None or top is None or p.z < bottom.z-.008 or p.z > top.z+.008:
            violations.append((part.name, tuple(round(value,3) for value in p)))
            break
(SOURCE/"fit_report.json").write_text(json.dumps({"part_count":len(cabin + troop_seats + swacs + ambulance + seat),"outside_hull":violations},indent=2))
assert not violations, violations

# Separately export the moving chair about its swivel bearing.
panel("Ramp load platform", (.436,.039,.405), (0,0,.204), steel,.008)
for side in (-1, 1):
    panel("Ramp edge", (.025,.063,.407), (side*.214,0,.205), titanium,.005)
    panel("Ramp safety marker", (.012,.004,.340), (side*.193,-.022,.208), amber,.002)
ramp = parts[:]
parts.clear()
panel("Telescoping tread", (.406,.025,.430), (0,-.008,.201), deck,.005)
for z in (.042,.121,.2,.279,.358):
    panel("Nonslip rib", (.375,.007,.014), (0,-.023,z), titanium,.002)
extension = parts[:]

hinge = Vector((0, 2.47, -.066))
for obj in ramp + extension:
    obj.location += hinge
for obj in extension:
    obj.location.z -= .025

def cut_hatch(mesh):
    """Partition the existing hull along the hatch boundaries, retaining its UVs."""
    bm = bmesh.new()
    bm.from_mesh(mesh.data)
    cuts = ((0,-.216,1),(0,.216,-1),(1,2.400,1),(2,.301,-1))
    for axis, value, _side in cuts:
        normal = Vector(tuple(float(i==axis) for i in range(3)))
        bmesh.ops.bisect_plane(bm, geom=[*bm.verts,*bm.edges,*bm.faces],
                               dist=1e-6, plane_co=normal*value, plane_no=normal)
    removed = [face for face in bm.faces if all(
        side*(face.calc_center_median()[axis]-value) > 1e-6 for axis,value,side in cuts)]
    assert removed, "No aft hull faces in hatch cut"
    bmesh.ops.delete(bm, geom=removed, context="FACES")
    bmesh.ops.dissolve_degenerate(bm, edges=list(bm.edges), dist=1e-6)
    bmesh.ops.triangulate(bm, faces=list(bm.faces))
    uv = bm.loops.layers.uv.active
    if uv:
        for face in bm.faces:
            loops = list(face.loops)
            a, b, c = (loop[uv].uv.copy() for loop in loops)
            if abs((b-a).cross(c-a)) < 1e-9:
                # Only rebuild collapsed UV triangles created at the opening.
                extent = max((loop.vert.co - loops[0].vert.co).length for loop in loops)
                if extent > 1e-7:
                    loops[1][uv].uv = a + Vector((.0005, 0))
                    loops[2][uv].uv = a + Vector((0, .0005))
    bm.to_mesh(mesh.data)
    bm.free()
    mesh.data.update()
    check = BVHTree.FromPolygons([v.co.copy() for v in mesh.data.vertices],
                                [list(f.vertices) for f in mesh.data.polygons])
    for x in (-.19,0,.19):
        for z in (-.05,.07,.20,.28):
            assert check.ray_cast(Vector((x,2.41,z)),Vector((0,1,0)))[0] is None, (x,z)

roof_slot = next(slot for slot, item in enumerate(hull.data.materials) if item.name == "Glass")
hull.data.materials[roof_slot] = roof_armor
cut_hatch(hull)
for label, objects, hidden in (("LCA transport fit",troop_seats,False),
                               ("SWACS sensor fit",swacs,True),
                               ("Ambulance medical fit",ambulance,True)):
    collection = bpy.data.collections.new(label)
    bpy.context.scene.collection.children.link(collection)
    for obj in objects:
        for parent in tuple(obj.users_collection):
            parent.objects.unlink(obj)
        collection.objects.link(obj)
        obj.hide_set(hidden)
hull.name = "Zodiac hull with rear aperture"
bpy.context.preferences.filepaths.save_version = 0
bpy.ops.wm.save_as_mainfile(filepath=str(DESTINATION/"Zodiac-Terellian-Hard-Roof.blend"))

def export_group(name, group, origin=(0,0,0), rebuild_uvs=True):
    bpy.ops.object.select_all(action="DESELECT")
    for part in group:
        part.hide_set(False)
        part.select_set(True)
    bpy.context.view_layer.objects.active = group[0]
    bpy.ops.object.convert(target="MESH")
    if len(group) > 1:
        bpy.ops.object.join()
    asset = bpy.context.object
    asset.name = name
    if rebuild_uvs:
        # Beveled faces and converted donor parts need valid tangents.
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.uv.smart_project(island_margin=.003)
        bpy.ops.object.mode_set(mode="OBJECT")
    asset.data.transform(Matrix.Translation(-Vector(origin)) @ asset.matrix_world)
    asset.matrix_world = Matrix.Identity(4)
    bpy.ops.export_scene.fbx(filepath=str(DESTINATION/(name+".fbx")),
        use_selection=True, add_leaf_bones=False, bake_anim=False, mesh_smooth_type="FACE")

export_group("SM_ZodiacTerellianCabin", cabin)
export_group("SM_ZodiacLCATroopFit", troop_seats)
export_group("SM_ZodiacSWACSFit", swacs)
export_group("SM_ZodiacAmbulanceFit", ambulance)
export_group("SM_ZodiacSwivelSeat", seat, (0,-1.46,0))
export_group("SM_ZodiacRearRamp", ramp, hinge)
export_group("SM_ZodiacRampExtension", extension, hinge + Vector((0,0,-.025)))
export_group("SM_ZodiacBoardingHull", [hull], rebuild_uvs=False)
