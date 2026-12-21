"""Author the Janek pavement and assemble the Proxima III buildings in Unreal."""
from pathlib import Path
import json
import math

import unreal as ue


root = Path(ue.Paths.project_dir())
destination = "/Game/Assets/Ground/JanekAirbase"
donor = "/Game/ModularSciFiColony/Meshes"
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)

# The pavement has a separate Blender source. Refitting the apron must
# not overwrite runway collision, normals or existing material assignments.
if "-JanekReimportRunway" in ue.SystemLibrary.get_command_line() or not assets.does_asset_exist(f"{destination}/SM_JanekRunwayAndApron"):
    ue.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.FBX 0")
    task = ue.AssetImportTask()
    task.filename = str(root / "ArtSource/Assets/Airbases/FBX/SM_JanekRunwayAndApron.fbx")
    task.destination_path = destination
    task.replace_existing = True
    task.automated = True
    options = ue.FbxImportUI()
    options.automated_import_should_detect_type = False
    options.mesh_type_to_import = ue.FBXImportType.FBXIT_STATIC_MESH
    options.import_materials = False
    options.import_textures = False
    options.static_mesh_import_data.combine_meshes = True
    options.static_mesh_import_data.auto_generate_collision = False
    options.static_mesh_import_data.normal_import_method = ue.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = options
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    assert task.imported_object_paths
    imported = assets.load_asset(f"{destination}/SM_JanekRunwayAndApron")
    material = assets.load_asset("/Game/Assets/Ground/Airbases/M_JanekRunway_PBR")
    assert material
    imported.set_material(0, material)
    assert assets.save_loaded_asset(imported, False)
runway = assets.load_asset(f"{destination}/SM_JanekRunwayAndApron")
assert runway

modules = {
    "floor": "SM_Floor_A_4x4m",
    "wall": "SM_Wall_A_4x4m",
    "window": "SM_Wall_B_4x4m_Window",
    "gate": "SM_Gate_A_4x4m",
    "roof": "SM_Roof_A_4x4m",
    "tank": "SM_Tank",
    "antenna": "SM_Antenna_A",
    "container": "SM_Container",
    "solar": "SM_SolarPanel",
}
mesh_by_kind = {kind: assets.load_asset(f"{donor}/{name}") for kind, name in modules.items()}
mesh_by_kind["tower"] = assets.load_asset("/Game/SciFiMegaBundle/SciFiEnvrionment/Meshes/SM_GrandTower1")
mesh_by_kind["relay"] = assets.load_asset("/Game/SciFiMegaBundle/ScFiHangarArea/Meshes/SM_RTower")
# Run BuildJanekMarkings.py first when rebuilding the source assets.
mesh_by_kind["seal"] = assets.load_asset(destination+"/SM_JanekAllianceMark")
mesh_by_kind["generator"] = assets.load_asset(destination+"/SM_JanekGenerator")
for key in ("battery","capacity","control_desk"):
    mesh_by_kind["desk" if key=="control_desk" else key] = assets.load_asset(
        "/Game/CITY_PACK/INTERIORS/GENERATOR_ROOM/MESHES/SM_"+key.upper())
assert all(isinstance(mesh, ue.StaticMesh) for mesh in mesh_by_kind.values())

# A cooked game cannot compile missing instance shader permutations on demand.
parents = set()
for mesh in mesh_by_kind.values():
    for slot in mesh.get_editor_property("static_materials"):
        parent = slot.material_interface
        while isinstance(parent, ue.MaterialInstanceConstant):
            parent = parent.get_editor_property("parent")
        assert isinstance(parent, ue.Material)
        parents.add(parent)
for parent in parents:
    if not parent.get_editor_property("used_with_instanced_static_meshes"):
        parent.set_editor_property("used_with_instanced_static_meshes", True)
        assert assets.save_loaded_asset(parent, False)

# Choose modules in ordinary metres. The airfield actor mounts each group as
# instances of the same native Unreal mesh.
instances = {kind: [] for kind in mesh_by_kind}


def place(kind, x, y, z, yaw=0., scale=(1., 1., 1.)):
    instances[kind].append([x, y, z, yaw, *scale])


def building(x, y, wide, deep, storeys, gates=(), glazed=False):
    """Build on the donor kit's 4 m grid, with front doors facing the flight line."""
    half_x, half_y = wide * 2., deep * 2.
    columns = [x - half_x + tile * 4. + 2. for tile in range(wide)]
    rows = [y - half_y + tile * 4. + 2. for tile in range(deep)]
    for px in columns:
        for py in rows:
            place("floor", px, py, -.52)
            place("roof", px, py, storeys * 4.)
    for level in range(storeys):
        z = level * 4.
        for index, px in enumerate(columns):
            place("gate" if level == 0 and index in gates else "wall", px, y - half_y, z)
            place("wall", px, y + half_y, z, 180.)
            if glazed and level == storeys - 1:
                place("window", px, y - half_y - 1.10, z, 180.)
        for index, py in enumerate(rows):
            place("wall", x - half_x, py, z, -90.)
            place("gate" if level == 0 and index in gates else "wall", x + half_x, py, z, 90.)
            if glazed and level == storeys - 1:
                place("window", x - half_x - 1.10, py, z, 90.)
                place("window", x + half_x + 1.10, py, z, -90.)


building(-22., -75., 7, 6, 3, (1, 2, 3, 4))
building(-20., -22., 6, 5, 2, (1, 2, 3))
building(-18., 35., 6, 5, 2, glazed=True)
# Proxima's 20 m footing clears the solar array and the operations block.
place("tower", 3., 66., 0.)
place("antenna", 3., 66., 35.)
place("relay", -1., 66., 35., 90.)
place("relay", 7., 66., 35., -90.)
place("antenna", -18., 35., 8.55, 90., (.7, .7, .7))
for y in range(-50, 27, 12):
    place("tank", 15., y, 0., 0., (1.5, 1.5, 1.25))
for x in (14., 18., 22.):
    for y in (43., 48.):
        place("solar", x, y, 0., 180.)
for x in (12., 15., 18.):
    place("container", x, -60., 0.)

# Four sloping faces of the existing Proxima III tower. The mounted mark
# follows the 2.40 m setback over 9.69 m rise, with 2 cm depth clearance.
face = 10. - 5. * 2.4 / 9.69 + .02
for dx, dy, yaw in [(0.,-face,0.), (face,0.,90.), (0.,face,180.), (-face,0.,270.)]:
    place("seal", 3.+dx, 66.+dy, 5., yaw, (5.,5.,5.))


def equipment(kind, x, y, deck, yaw=0.):
    # CITY_PACK uses several pivot conventions, including a floating tank.
    box = mesh_by_kind[kind].get_bounding_box()
    centre = (box.min + box.max) * .005
    angle = math.radians(yaw)
    dx = centre.x*math.cos(angle) - centre.y*math.sin(angle)
    dy = centre.x*math.sin(angle) + centre.y*math.cos(angle)
    place(kind, round(x-dx, 5), round(y-dy, 5), round(deck-box.min.z*.01, 5), yaw)


# Two banks of equipment with a 5 m through aisle. Keep the complete pad
# east of the tanks and south of the tower. No encroachment on flight lanes.
floor_z = mesh_by_kind["floor"].get_bounding_box().max.z*.01
for cy, direction in [(6.,0.), (14.,180.)]:
    for x,kind in [(32.,"generator"), (36.,"generator"), (40.,"capacity"),
                   (44.,"generator"), (48.,"generator"), (52.,"capacity")]:
        place("floor", x, cy, .10-floor_z)
        equipment(kind, x, cy, .10, direction)
# Sheltered switchboard at the east end, open on the apron side.
for y in (6.,10.,14.):
    for x in (62.,66.):
        place("floor", x, y, .10-floor_z)
        place("roof", x, y, 4.10)
    place("wall",68.,y,.10,90.)
for x in (62.,66.):
    place("wall",x,4.,.10)
    place("wall",x,16.,.10,180.)
equipment("desk",65.,10.,.10,-90.)
for y in (6.,14.):
    equipment("battery",63.,y,.10)
# Freight staging opposite the hangar, with two 6 m forklift lanes.
for x in (33.,43.,53.):
    for y in (-78.,-75.,-72.):
        for dx in (-1.1,1.1):
            place("container", x+dx, y, 0.)
for y in (-76.,-68.):
    equipment("desk",63.,y,0.,-90.)

site = root / "Content/GameData/Galaxy/JanekAirbaseBuildings.json"
site.write_text(json.dumps({
    "groups": [{"mesh": mesh_by_kind[kind].get_path_name(), "instances": placements}
               for kind, placements in instances.items()],
}, indent=2) + "\n", encoding="utf-8")
report = {"donor_modules": len(mesh_by_kind), "placed_parts": sum(map(len, instances.values()))}
bounds = runway.get_bounding_box()
report["runway_bounds"] = [[bounds.min.x, bounds.min.y, bounds.min.z],
                           [bounds.max.x, bounds.max.y, bounds.max.z]]
report_path = root / "Saved/JanekAirbaseRefit/UnrealAssetFit.json"
report_path.parent.mkdir(parents=True, exist_ok=True)
report_path.write_text(json.dumps(report, indent=2), encoding="utf-8")
ue.log("JANEK_AIRBASE_MESHES_SAVED")
