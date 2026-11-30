"""Mount the window-cut hull and furnish both measured window rows in a review map."""
from functools import lru_cache
import json
from pathlib import Path

import unreal

ROOT = Path(unreal.Paths.project_dir())
SOURCE = ROOT / "ArtSource/Assets/Orion/Windows"
BASE_MAP = "/Game/ThirdPerson/Maps/OrionWindowDeckReview"
REVIEW_MAP = "/Game/ThirdPerson/Maps/OrionForwardWindowsReview"
DEST = "/Game/Models/Orion/Windows"
HULL = "SM_OrionHullForwardWindows"
FENRIS = "/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/"
OPS = "/Game/OrionMarsOperations/Meshes/"
FURNITURE = "/Game/SciFiOrionMarsLivingQuarters/Meshes/FurnitureMeshes/"
FLOOR_MATERIAL = "/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate"
GLASS_MATERIAL = "/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass"
X0, X1 = 464.0, 624.0
FLOOR_LEVELS = (18.30, 28.25)
ROOM_DOORS = (480., 512., 544., 576., 608.)

assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)


@lru_cache(maxsize=None)
def asset(path):
    obj = assets.load_asset(path)
    assert obj, path
    return obj


def vector(x, y, z):
    return unreal.Vector(100.0*x, 100.0*y, 100.0*z)


def fit(label, mesh, center, dimensions, material=None, collides=False):
    bounds = mesh.get_bounds()
    extents = bounds.box_extent
    scale = unreal.Vector(*(desired * 100 / (2 * span)
                             for desired, span in zip(dimensions, (extents.x, extents.y, extents.z))))
    offset = bounds.origin
    position = vector(*center) - unreal.Vector(offset.x*scale.x, offset.y*scale.y, offset.z*scale.z)
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, position)
    actor.set_actor_label("Forward windows / " + label)
    actor.set_actor_scale3d(scale)
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(mesh)
    component.set_collision_profile_name("BlockAll" if collides else "NoCollision")
    if material:
        component.set_material(0, material)
    return actor


def cube(label, x, y, z, dx, dy, dz, material, collides=True):
    return fit(label, asset("/Engine/BasicShapes/Cube"), (x, y, z), (dx, dy, dz), material, collides)


def mount_hull():
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / "OrionHullForwardWindows.fbx")
    task.destination_path = DEST
    task.destination_name = HULL
    task.automated = True
    task.save = False
    options = unreal.FbxImportUI()
    options.import_as_skeletal = False
    options.import_materials = False
    options.import_textures = False
    options.static_mesh_import_data.set_editor_property("auto_generate_collision", False)
    options.static_mesh_import_data.set_editor_property("generate_lightmap_u_vs", False)
    task.options = options
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = asset(f"{DEST}/{HULL}")

    old_hull, = (actor for actor in actors.get_all_level_actors()
                 if actor.get_actor_label() == "OrionHullWithoutLaunchInterior")
    component = old_hull.get_component_by_class(unreal.StaticMeshComponent)
    previous = component.get_editor_property("static_mesh")
    old_bounds, new_bounds = previous.get_bounds(), mesh.get_bounds()
    assert (old_bounds.box_extent - new_bounds.box_extent).length() < 5, (old_bounds, new_bounds)
    assert (old_bounds.origin - new_bounds.origin).length() < 5, (old_bounds, new_bounds)
    assert old_hull.get_actor_location().length() < 3, old_hull.get_actor_location()
    material_by_name = {"Hull": component.get_material(0), "Hangar": component.get_material(1),
                        "WindowReveal": asset(FLOOR_MATERIAL)}
    slots = mesh.get_editor_property("static_materials")
    assert len(slots) == 3, [str(slot.get_editor_property("material_slot_name")) for slot in slots]
    for index, slot in enumerate(slots):
        mesh.set_material(index, material_by_name[str(slot.get_editor_property("material_slot_name"))])
    assert assets.save_loaded_asset(mesh)
    for index in range(len(slots)):
        component.set_material(index, mesh.get_material(index))
    component.set_static_mesh(mesh)
    old_hull.set_actor_label("Orion hull with 88 forward windows")


def strips_without_door(start, end):
    previous = start
    for x in ROOM_DOORS:
        yield previous, x - 1.05
        previous = x + 1.05
    yield previous, end


def furnish(side, row, openings):
    port = "Port" if side < 0 else "Starboard"
    prefix = f"{port} Deck {row+1}"
    floor = FLOOR_LEVELS[row]
    ceiling = openings[0]["high"] + .5
    surround = asset(FLOOR_MATERIAL)
    wall = asset(OPS + "InnerOfficeWalls/SM_InterWall_Side_Full_Solid")
    roof = asset(FENRIS + "Fenris_Corridor_C_Ceiling_A_250x300cm_03_Lights_001")
    glass = asset(GLASS_MATERIAL)

    def part(label, x, offset, z, dx, dy, dz, material=surround, collides=True):
        cube(prefix+" "+label, x, side*offset, z, dx, dy, dz, material, collides)

    part("deck slab", (X0+X1)/2, 184.75, floor-.16, X1-X0, 20.5, .32)
    access = X0 + 4.0 if row == 1 else X0
    part("hall inboard collider", (access+X1)/2, 174.5, floor+1.65, X1-access, .18, 3.3)
    length = (X1-X0)/53
    for n in range(53):
        x = X0 + (n+.5)*length
        if x-length*.5 >= access:
            fit(prefix+" Orion wall detail", wall, (x, side*174.66, floor+1.65), (length, .12, 3.3))
        fit(prefix+" Fenris hallway ceiling", roof, (x, side*176.75, floor+3.32), (length, 4.5, .25))
    for a, b in strips_without_door(X0, X1):
        part("hall-to-room wall", (a+b)/2, 179, floor+1.65, b-a, .18, 3.3)
        count = max(1, round((b-a)/3))
        for n in range(count):
            tile = (b-a)/count
            fit(prefix+" Orion room-side panel", wall, (a+(n+.5)*tile, side*178.84, floor+1.65),
                (tile, .12, 3.3))
    for x in ROOM_DOORS:
        part("doorway head", x, 179, floor+2.9, 2.1, .18, .8)
    for x in range(464, 625, 32):
        width = 13.0 if x == 624 and row == 0 else 16.0
        part("room partition", x, 179 + width/2, (floor+ceiling)/2, .22, width, ceiling-floor)
    part("room ceiling", (X0+X1)/2, 187.0, ceiling+.12, X1-X0, 16, .24)
    part("hall end cap", X1, 176.75, floor+1.65, .18, 4.5, 3.3)

    low, high = openings[0]["low"], openings[0]["high"]
    part("hull join sill", (X0+X1)/2, 194.95, (floor+low)/2, X1-X0, .15, low-floor)
    part("hull join lintel", (X0+X1)/2, 194.95, (high+ceiling)/2, X1-X0, .15, ceiling-high)
    left = X0
    for pane in openings:
        a, b = (pane["x"] - pane["width"]*.5, pane["x"] + pane["width"]*.5)
        part("hull join mullion", (left+a)/2, 194.95, (low+high)/2, a-left, .15, high-low)
        part("replaceable glazing", pane["x"], 195.12, (low+high)/2, pane["width"], .045, high-low, glass)
        left = b
    part("hull join end stile", (left+X1)/2, 194.95, (low+high)/2, X1-left, .15, high-low)

    for index, x in enumerate(ROOM_DOORS, 1):
        table = asset(FURNITURE + "SM_Table_B")
        seat = asset(FURNITURE + "SM_Chair_Dinning")
        fit(prefix+f" room {index} table", table, (x, side*187.5, floor+.43), (1.30, .9, .86), collides=True)
        for s in (-1, 1):
            fit(prefix+" chair", seat, (x+s*1.25, side*187.5, floor+.46), (.54, .54, .92), collides=True)
        for y, z, strength, radius in ((176.6, floor+3.05, 1100, 1500), (187.5, ceiling-.35, 3400, 2100)):
            actor = actors.spawn_actor_from_class(unreal.PointLight, vector(x, side*y, z))
            actor.set_actor_label("Forward windows / " + prefix + " lighting")
            light = actor.get_component_by_class(unreal.PointLightComponent)
            light.set_intensity(strength)
            light.set_attenuation_radius(radius)
            light.set_cast_shadows(False)


def join_levels(side):
    low, high = FLOOR_LEVELS
    material = asset(FLOOR_MATERIAL)
    landing = (low+high)/2
    for flight, (y, start, direction, bottom) in enumerate(((176.75, X0, -1, low), (173.55, X0-8.4, 1, landing))):
        for step in range(28):
            rise = (high-low)/2 * (step+1)/28
            x = start+direction*(step+.5)*.3
            cube(f"stair {side} {flight} {step}", x, side*y, bottom+rise/2,
                 .30, 2.9, rise, material)
    cube(f"turn landing {side}", X0-9.85, side*175.15, landing-.17, 2.90, 6.1, .34, material)
    cube(f"upper stair access {side}", X0+2, side*172.9, high-.17, 4.0, 3.2, .34, material)
    for y in (171.95, 178.35):
        cube(f"stair enclosure {side}", X0-5.65, side*y, (low+high+3.4)/2,
             11.3, .16, high+3.4-low, material)
    cube(f"stair end wall {side}", X0-11.3, side*175.15, (low+high+3.4)/2,
         .16, 6.4, high+3.4-low, material)


def join_previous_decks(side):
    floor = -2.341747139 + 4.2
    height = FLOOR_LEVELS[0] - floor
    material = asset(FLOOR_MATERIAL)
    old_label = ("PORT" if side < 0 else "STARBOARD") + " DECK 2  OBSERVATION end wall"
    boundary, = (actor for actor in actors.get_all_level_actors()
                 if actor.get_actor_label().endswith(old_label)
                 and abs(actor.get_actor_location().x / 100 - 632) < .1)
    steel = boundary.get_component_by_class(unreal.StaticMeshComponent).get_material(0)
    assert actors.destroy_actor(boundary)
    for a, b in ((185.5, 186.55), (189.45, 204.0)):
        cube("existing upper room doorway return", 632, side*(a+b)/2, floor+1.9,
             .24, b-a, 3.8, steel)
    cube("existing upper room doorway header", 632, side*188, floor+3.32,
         .24, 2.9, .96, steel)
    for flight in range(3):
        start = 632.0 if flight % 2 == 0 else 624.0
        direction = -1 if flight % 2 == 0 else 1
        y = 188.0 + 3.0*flight
        bottom = floor + height/3 * flight
        for step in range(31):
            depth = 8/31
            rise = height/3 * (step+1)/31
            cube(f"access stair {side} {flight} {step}", start+direction*(step+.5)*depth, side*y,
                 bottom+rise/2, depth, 2.9, rise, material)
        end_height = bottom + height/3
        if flight < 2:
            x = 623.15 if direction < 0 else 632.85
            cube(f"access stair landing {side} {flight}", x, side*(y+1.5), end_height-.17,
                 1.7, 5.9, .34, material)
        for edge in (-1, 1):
            for step in range(0, 31, 3):
                depth = 8/31
                rise = height/3 * (step+1)/31
                cube("access stair edge guard", start+direction*(step+1.5)*depth,
                     side*(y+edge*1.445), bottom+rise+.43, depth*3, .10, .86, material)
    cube("forward deck arrival threshold", 624, side*194, FLOOR_LEVELS[0]-.16, .15, 1.9, .32, material)


def main():
    assert not assets.does_asset_exist(REVIEW_MAP), "Preserve the existing review map."
    assert levels.new_level_from_template(REVIEW_MAP, BASE_MAP)
    mount_hull()
    windows = json.loads((SOURCE / "forward_windows.json").read_text())
    for side in (-1, 1):
        for row in (0, 1):
            panes = [pane for pane in windows if pane["side"] == side and pane["row"] == row]
            assert len(panes) == 22
            furnish(side, row, panes)
        join_levels(side)
        join_previous_decks(side)
    starts = [actor for actor in actors.get_all_level_actors() if isinstance(actor, unreal.PlayerStart)]
    assert starts
    starts[0].set_actor_location(vector(614, -176.75, FLOOR_LEVELS[0]+1.05), False, False)
    starts[0].set_actor_rotation(unreal.Rotator(yaw=180), False)
    assert levels.save_current_level()
    unreal.log("ORION_FORWARD_WINDOW_REVIEW 88 fitted panes, four hallways and 20 furnished rooms")


if __name__ == "__main__":
    main()
