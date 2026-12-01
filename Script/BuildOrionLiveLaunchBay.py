"""Bake the normal launch review and its editable furnishings into Orion-local presentation data."""
from collections import defaultdict
from hashlib import sha256
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from BuildOrionForwardWindowReview import fit, join_previous_decks

BASE_LEVEL = "/Game/ThirdPerson/Maps/OrionReadyRoomReview"
LEVEL = "/Game/ThirdPerson/Maps/OrionForwardWindowsReview"
DEST = "/Game/Models/Orion/LaunchBay"
NAME = "DA_OrionLaunchBay"
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level(BASE_LEVEL)
player_start, = [actor.get_actor_transform() for actor in actors.get_all_level_actors()
                 if isinstance(actor, unreal.PlayerStart)]
assert levels.load_level(LEVEL)

existing_labels = {actor.get_actor_label() for actor in actors.get_all_level_actors()}
for side in (-1, 1):
    if f"Forward windows / access stair {side} 0 0" not in existing_labels:
        join_previous_decks(side)

# Replace the old blind wall with the inboard room entrances below.
for actor in actors.get_all_level_actors():
    if not isinstance(actor, unreal.StaticMeshActor):
        continue
    label = actor.get_actor_label()
    if not label.startswith(("Forward windows / Port Deck ", "Forward windows / Starboard Deck ")):
        continue
    if not label.endswith(("hall inboard collider", "Orion wall detail")):
        continue
    assert actors.destroy_actor(actor)

# Fill the corridor between room entrances and light the stair turns. Keep the
# original room lights and mark these fixtures so re-baking does not stack them.
def update_corridor_lighting():
    prefix = "Forward windows / corridor fixture "
    for actor in actors.get_all_level_actors():
        if not isinstance(actor, unreal.PointLight):
            continue
        label = actor.get_actor_label()
        local_y = abs(actor.get_actor_location().y)
        if label.startswith(prefix) or (label.startswith("Forward windows / ")
                and label.endswith(" lighting") and local_y < 17900):
            assert actors.destroy_actor(actor)

    def fixture(label, x, y, z, intensity, radius):
        actor = actors.spawn_actor_from_class(unreal.PointLight, unreal.Vector(x, y, z))
        actor.set_actor_label(prefix + label)
        light = actor.get_component_by_class(unreal.PointLightComponent)
        light.set_editor_property("intensity_units", unreal.LightUnits.LUMENS)
        light.set_intensity(intensity)
        light.set_attenuation_radius(radius)
        light.set_cast_shadows(False)

    for side in (-1, 1):
        for floor in (1830, 2825):
            for x in range(46900, 62400, 1000):
                fixture(f"{side} {floor} {x}", x, side * 17675, floor + 275, 700, 780)
        for index, (x, y, z) in enumerate(((45415, 17515, 2570), (63285, 19250, 1540), (62315, 18950, 1000))):
            fixture(f"stair {side} {index}", x, side * y, z, 500, 520)

update_corridor_lighting()


def update_corridor_conduits():
    prefix = "Forward windows / ceiling conduit "
    mesh = assets.load_asset("/Game/OrionMarsOperations/Meshes/Floors_Ceilings/SM_CeilingHoses_A")
    assert mesh
    bounds = mesh.get_bounds()
    for actor in actors.get_all_level_actors():
        if actor.get_actor_label().startswith(prefix):
            assert actors.destroy_actor(actor)

    def run(label, start, end, offset, z, along_y=False):
        count = max(1, round((end - start) / 850))
        length = (end - start) / count
        rotation = unreal.Rotator(yaw=90 if along_y else 0)
        scale = unreal.Vector(length / (2 * bounds.box_extent.x),
                              38 / (2 * bounds.box_extent.y), 26 / (2 * bounds.box_extent.z))
        origin = unreal.Vector(bounds.origin.x * scale.x, bounds.origin.y * scale.y,
                               bounds.origin.z * scale.z)
        if along_y:
            origin = unreal.Vector(-origin.y, origin.x, origin.z)
        for index in range(count):
            center = start + (index + .5) * length
            x, y = (offset, center) if along_y else (center, offset)
            actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(x, y, z) - origin, rotation)
            actor.set_actor_label(f"{prefix}{label} {index + 1}")
            actor.set_actor_scale3d(scale)
            component = actor.get_component_by_class(unreal.StaticMeshComponent)
            component.set_static_mesh(mesh)
            component.set_collision_profile_name("NoCollision")

    for side in (-1, 1):
        for floor in (1830, 2825):
            run(f"hall {side} {floor}", 46450, 62350, side * 17495, floor + 300)
        y0, y1 = sorted((side * 8580, side * 18530))
        run(f"outboard {side}", y0, y1, 65200, 110, along_y=True)
        run(f"catwalk {side}", 66550, 70150, side * 8080, 185)


update_corridor_conduits()


def update_window_stairs():
    prefix = "Forward windows / Fenris tread "
    backing_prefix = "Forward windows / stair steel backing "
    mesh = assets.load_asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/Fenris_Corridor_StairStep_01_001")
    deck = assets.load_asset("/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate")
    assert mesh and deck
    bounds = mesh.get_bounds()
    for actor in actors.get_all_level_actors():
        if not isinstance(actor, unreal.StaticMeshActor):
            continue
        label = actor.get_actor_label()
        if label.startswith((prefix, backing_prefix)):
            assert actors.destroy_actor(actor)
            continue
        window_stair = label.startswith(("Forward windows / stair ", "Forward windows / access stair "))
        interdeck_stair = label.startswith("Orion window decks / ") and " interdeck stair tread" in label
        if not ((window_stair and label.rsplit(" ", 1)[-1].isdigit()) or interdeck_stair):
            continue

        # Keep the existing riser for walking collision and fit the pack tread at its top.
        center, extent = actor.get_actor_bounds(False)
        thickness = min(16., 2 * extent.z)
        backing = actors.spawn_actor_from_class(unreal.StaticMeshActor,
            center - unreal.Vector(0, 0, 1.5))
        backing.set_actor_label(backing_prefix + label.split(" / ", 1)[-1])
        backing.set_actor_scale3d(unreal.Vector((2 * extent.x + 1) / 100, 2 * extent.y / 100,
                                                (2 * extent.z - 3) / 100))
        backing_mesh = backing.get_component_by_class(unreal.StaticMeshComponent)
        backing_mesh.set_static_mesh(actor.get_component_by_class(unreal.StaticMeshComponent)
                                     .get_editor_property("static_mesh"))
        backing_mesh.set_material(0, deck)
        backing_mesh.set_collision_profile_name("NoCollision")
        scale = unreal.Vector(extent.y / bounds.box_extent.x, extent.x / bounds.box_extent.y,
                              thickness / (2 * bounds.box_extent.z))
        origin = bounds.origin
        center += unreal.Vector(origin.y * scale.y, -origin.x * scale.x,
                                extent.z - thickness / 2 - origin.z * scale.z)
        tread = actors.spawn_actor_from_class(unreal.StaticMeshActor, center, unreal.Rotator(yaw=90))
        tread.set_actor_label(prefix + label.split(" / ", 1)[-1])
        tread.set_actor_scale3d(scale)
        component = tread.get_component_by_class(unreal.StaticMeshComponent)
        component.set_static_mesh(mesh)
        component.set_collision_profile_name("NoCollision")
        actor.set_actor_hidden_in_game(True)


update_window_stairs()


def fit_window_room_envelope():
    prefix = "Forward windows / sealed envelope "
    source = Path(unreal.Paths.project_dir()) / "ArtSource/Assets/Orion/Windows"
    panes = json.loads((source / "forward_windows.json").read_text())
    cube = assets.load_asset("/Engine/BasicShapes/Cube")
    deck = assets.load_asset("/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate")
    glass = assets.load_asset("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass")
    assert len(panes) == 88 and cube and deck and glass

    hull, = (actor for actor in actors.get_all_level_actors()
             if actor.get_actor_label() == "Orion hull with 88 forward windows")
    hull_component = hull.get_component_by_class(unreal.StaticMeshComponent)
    hull_mesh = hull_component.get_editor_property("static_mesh")
    fbx = source / "OrionHullForwardWindows.fbx"
    source_hash = sha256(fbx.read_bytes()).hexdigest()
    metadata = unreal.EditorAssetLibrary
    if metadata.get_metadata_tag(hull_mesh, "OrionWindowSource") != source_hash:
        hull_bounds = hull_mesh.get_bounds()
        materials = [hull_component.get_material(index) for index in range(3)]
        task = unreal.AssetImportTask()
        task.filename = str(fbx)
        task.destination_path = "/Game/Models/Orion/Windows"
        task.destination_name = "SM_OrionHullForwardWindows"
        task.automated = True
        task.replace_existing = True
        options = unreal.FbxImportUI()
        options.import_as_skeletal = False
        options.import_materials = False
        options.import_textures = False
        options.static_mesh_import_data.set_editor_property("auto_generate_collision", False)
        task.options = options
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        imported, = task.get_objects()
        assert imported == hull_mesh
        new_bounds = imported.get_bounds()
        assert (hull_bounds.origin - new_bounds.origin).length() < 5
        assert (hull_bounds.box_extent - new_bounds.box_extent).length() < 5
        for index, material in enumerate(materials):
            imported.set_material(index, material)
        metadata.set_metadata_tag(imported, "OrionWindowSource", source_hash)
        assert assets.save_loaded_asset(imported)

    old_join_labels = ("hull join sill", "hull join lintel", "hull join mullion", "hull join end stile",
                       "replaceable glazing")
    for actor in actors.get_all_level_actors():
        label = actor.get_actor_label()
        if label.startswith(prefix) or (isinstance(actor, unreal.StaticMeshActor) and
                label.startswith("Forward windows / ") and label.endswith(old_join_labels)):
            assert actors.destroy_actor(actor)

    def box(label, center, size, material, rotation=unreal.Rotator(), hidden=False):
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(*(100 * axis for axis in center)), rotation)
        actor.set_actor_label(prefix + label)
        actor.set_actor_scale3d(unreal.Vector(*size))
        component = actor.get_component_by_class(unreal.StaticMeshComponent)
        component.set_static_mesh(cube)
        component.set_material(0, material)
        component.set_collision_profile_name("BlockAll")
        actor.set_actor_hidden_in_game(hidden)

    def sign(label, message, x, y, z, yaw):
        actor = actors.spawn_actor_from_class(unreal.TextRenderActor,
            unreal.Vector(100 * x, 100 * y, 100 * z), unreal.Rotator(yaw=yaw))
        actor.set_actor_label(prefix + label)
        text = actor.get_component_by_class(unreal.TextRenderComponent)
        text.set_text(message)
        text.set_world_size(24.)
        text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        text.set_text_render_color(unreal.Color(155, 220, 232, 255))

    furniture = "/Game/SciFiOrionMarsLivingQuarters/Meshes/FurnitureMeshes/"
    table = assets.load_asset(furniture + "SM_Table_B")
    chair = assets.load_asset(furniture + "SM_Chair_Dinning")
    assert table and chair

    for side in (-1, 1):
        def side_panel(label, x0, x1, y0, y1, z0, z1):
            box(f"{side} {label}", ((x0 + x1) / 2, side * (y0 + y1) / 2, (z0 + z1) / 2),
                (x1 - x0, y1 - y0, z1 - z0), deck)

        for row, floor in enumerate((18.30, 28.25)):
            row_panes = sorted((pane for pane in panes if pane["side"] == side and pane["row"] == row),
                               key=lambda pane: pane["x"])
            assert len(row_panes) == 22
            first = row_panes[0]
            low, high = first["low"], first["high"]
            ceiling = high + .5
            slope = first["slopeYPerZ"]
            angle = math.atan(slope)

            def wall_y(z):
                return first["interiorY"] + slope * (z - (low + high) / 2)

            def sloped_panel(label, x0, x1, z0, z1, material, thickness, offset):
                z = (z0 + z1) / 2
                box(f"{side} {row} {label}", ((x0 + x1) / 2, wall_y(z) + side * offset, z),
                    (x1 - x0, thickness, (z1 - z0) / math.cos(angle)), material,
                    unreal.Rotator(roll=math.degrees(angle)))

            for pane in row_panes:
                x0, x1 = pane["x"] - pane["width"] / 2, pane["x"] + pane["width"] / 2
                sloped_panel("glazing", x0 - .012, x1 + .012, low - .012, high + .012, glass, .045, 0)

            side_panel(f"room ceiling return {row}", 464, 624, 194.97, abs(wall_y(ceiling)) + .17,
                       ceiling, ceiling + .24)
            side_panel(f"room floor return {row}", 464, 624, 194.97, abs(wall_y(floor)) + .13,
                       floor - .32, floor - .015)
            mullions = [(a["x"] + b["x"]) / 2 for a, b in zip(row_panes, row_panes[1:])]
            for x in range(464, 625, 32):
                anchor = min(mullions, key=lambda pos: abs(pos - x)) if 464 < x < 624 else x
                for index in range(4):
                    z0 = floor + index * (ceiling - floor) / 4
                    z1 = floor + (index + 1) * (ceiling - floor) / 4
                    y0, y1 = 194.95, abs(wall_y(z1))
                    yaw = -side * math.degrees(math.atan2(anchor - x, y1 - y0))
                    box(f"{side} divider collision {row} {x} {index}",
                        ((x + anchor) / 2, side * (y0 + y1) / 2, (z0 + z1) / 2),
                        (.22, math.hypot(y1 - y0, anchor - x), z1 - z0), deck,
                        unreal.Rotator(yaw=yaw), hidden=True)
            for x in range(480, 609, 32):
                for offset in (-8, 8):
                    z = floor + 4.35
                    light_actor = actors.spawn_actor_from_class(unreal.PointLight,
                        unreal.Vector(100 * (x + offset), 100 * (wall_y(z) - side * 2.6), 100 * z))
                    light_actor.set_actor_label(f"{prefix}{side} {row} window wall wash {x + offset}")
                    light = light_actor.get_component_by_class(unreal.PointLightComponent)
                    light.set_editor_property("intensity_units", unreal.LightUnits.LUMENS)
                    light.set_intensity(760)
                    light.set_attenuation_radius(850)
                    light.set_cast_shadows(False)
            side_panel(f"room inner clerestory closure {row}", 464, 624, 178.91, 179.09,
                       floor + 3.29, ceiling + .04)
            side_panel(f"corridor ceiling backing {row}", 464, 624, 174.40, 179.10,
                       floor + 3.46, floor + 3.64)

            room_start = 468.12 if row else 464.
            side_panel(f"inboard rooms floor {row}", room_start, 624.03, 163.90, 174.52,
                       floor - .26, floor - .008)
            side_panel(f"inboard rooms ceiling {row}", room_start, 624.03, 163.90, 174.56,
                       floor + 3.46, floor + 3.64)
            side_panel(f"inboard rooms back wall {row}", room_start, 624.03, 163.90, 164.10,
                       floor - .03, floor + 3.54)
            for x in (room_start + .09, 520., 568., 623.94):
                side_panel(f"inboard rooms dividing wall {row} {x}", x - .09, x + .09, 164.06, 174.51,
                           floor - .03, floor + 3.54)

            previous = room_start
            for x, name in ((494., "CREW WORKROOM"), (544., "BRIEFING ROOM"), (596., "DUTY OFFICE")):
                side_panel(f"inboard corridor wall {row} {x}", previous, x - 1.22, 174.39, 174.56,
                           floor - .03, floor + 3.54)
                side_panel(f"inboard entrance header {row} {x}", x - 1.22, x + 1.22, 174.39, 174.56,
                           floor + 2.45, floor + 3.54)
                previous = x + 1.22
                sign(f"{side} room sign {row} {x}", name, x, side * 174.60, floor + 2.94, side * 90)
                for prop, mesh, position, size in (
                    ("table", table, (x - 2, side * 168., floor + .43), (1.5, .9, .86)),
                    ("chair", chair, (x - 2, side * 169.2, floor + .46), (.54, .54, .92)),
                ):
                    furnishing = fit(prop, mesh, position, size, collides=True)
                    furnishing.set_actor_label(f"{prefix}{side} inboard room {row} {x} {prop}")
                light_actor = actors.spawn_actor_from_class(unreal.PointLight,
                    unreal.Vector(x * 100, side * 16900, (floor + 3.12) * 100))
                light_actor.set_actor_label(f"{prefix}{side} inboard room light {row} {x}")
                light = light_actor.get_component_by_class(unreal.PointLightComponent)
                light.set_editor_property("intensity_units", unreal.LightUnits.LUMENS)
                light.set_intensity(1100)
                light.set_attenuation_radius(850)
                light.set_cast_shadows(False)
            side_panel(f"inboard end of corridor wall {row}", previous, 624.03, 174.39, 174.56,
                       floor - .03, floor + 3.54)
            route = "VIA OBSERVATION DECK · OPS MEZZANINE" if row == 0 else "STAIRS DOWN · OPS MEZZANINE / FLIGHT DECK"
            route = route + "  >" if (side < 0) == (row == 0) else "<  " + route
            for x in (476., 548., 614.):
                sign(f"{side} return wayfinding {row} {x}", route, x, side * 178.83, floor + 2.85, -side * 90)

        side_panel("lower to upper stair ceiling", 452.69, 468.12, 171.22, 179.08, 31.66, 31.88)
        side_panel("stairwell inner facing", 452.64, 464.07, 171.75, 171.94, 18.07, 31.74)
        side_panel("stairwell outer facing", 452.64, 464.07, 178.37, 178.57, 18.07, 31.74)
        side_panel("stairwell base", 452.62, 464.04, 171.77, 178.55, 17.87, 18.07)
        side_panel("stairwell end closure", 452.60, 452.77, 171.75, 178.58, 18.04, 31.75)
        side_panel("upper corridor stairwall return", 463.95, 468.15, 178.98, 179.18, 28.19, 31.76)
        side_panel("lower corridor stairwall return", 463.95, 468.15, 178.98, 179.18, 18.24, 21.76)
        side_panel("upper landing inner wall", 463.94, 468.10, 171.22, 171.40, 28.21, 31.67)
        side_panel("upper landing inner corner", 463.94, 464.10, 171.37, 171.86, 28.21, 31.67)
        side_panel("upper landing end wall", 467.98, 468.12, 171.35, 174.47, 28.21, 31.67)
        side_panel("upper landing corridor threshold", 464.13, 467.91, 174.24, 174.80, 28.07, 28.26)
        side_panel("upper stair landing threshold", 463.80, 464.20, 172.10, 174.38, 28.08, 28.26)
        side_panel("lower corridor stair threshold", 463.92, 464.22, 175.32, 178.17, 18.11, 18.31)
        side_panel("stair bulkhead between decks", 463.94, 464.06, 171.37, 179.08, 21.78, 28.24)
        side_panel("lower doorway inboard jamb", 463.94, 464.06, 171.37, 175.28, 18.25, 21.79)
        side_panel("lower doorway outboard jamb", 463.94, 464.06, 178.23, 179.08, 18.25, 21.79)
        side_panel("outboard stair ceiling", 622.25, 633.85, 186.50, 195.45, 21.64, 21.86)
        side_panel("outboard stair base", 622.23, 633.87, 186.40, 195.61, 1.48, 1.84)
        side_panel("outboard stair interior wall", 622.25, 632.02, 186.38, 186.54, 1.82, 21.66)
        side_panel("outboard stair exterior wall", 622.25, 633.85, 195.47, 195.66, 1.82, 21.66)
        side_panel("outboard stair lower bulkhead", 622.24, 622.38, 186.54, 195.65, 1.82, 18.28)
        side_panel("outboard arrival jamb", 622.24, 622.38, 194.93, 195.65, 18.27, 21.66)
        side_panel("outboard stair aft bulkhead", 633.70, 633.85, 186.54, 195.65, 4.40, 21.66)
        side_panel("catwalk ceiling", 665.19, 701.61, 80.42, 85.58, 2.15, 2.35)
        sign(f"{side} observation return", "OPS MEZZANINE · CREW SERVICES · FLIGHT DECK",
             634.1, side * 190., 4.6, 180)
        sign(f"{side} catwalk return", "OPS MEZZANINE / FLIGHT DECK",
             696., side * 83., 1.35, 180)

    unreal.log("ORION_WINDOW_ENVELOPE fitted 88 sloped apertures and closed room, stair and catwalk ceiling seams")


fit_window_room_envelope()


def update_review_starfield():
    label = "Orion review starfield"
    for actor in actors.get_all_level_actors():
        if actor.get_actor_label() == label:
            assert actors.destroy_actor(actor)
    pack = "/Game/Space_Creator/Star_Creator/Star_Creator_Original/"
    mesh = assets.load_asset(pack + "Meshes/Mesh_Skysphere")
    material = assets.load_asset("/Game/Asteroid_Library/Space_Skybox_Library_16k_Sample/Material_Instances/MI_Skybox_024")
    assert mesh and material
    sky = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector())
    sky.set_actor_label(label)
    scale = 2000000 / mesh.get_bounds().sphere_radius
    sky.set_actor_scale3d(unreal.Vector(scale, scale, scale))
    component = sky.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(mesh)
    component.set_material(0, material)
    component.set_collision_profile_name("NoCollision")
    component.set_cast_shadow(False)


update_review_starfield()
review_start, = (actor for actor in actors.get_all_level_actors() if isinstance(actor, unreal.PlayerStart))
review_start.set_actor_location(unreal.Vector(60800, -19070, 1935), False, False)
review_start.set_actor_rotation(unreal.Rotator(yaw=-90), False)
assert levels.save_current_level()
scene = actors.get_all_level_actors()

room_bounds = []
for actor in scene:
    if not isinstance(actor, unreal.StaticMeshActor):
        continue
    label = actor.get_actor_label()
    if not any(part in label.lower() for part in (
            "room", "workshop", "galley", "medbay", "berth", "cabin", "passage",
            "observation", "envelope", "catwalk", "stair", "machinery", "crew junction")):
        continue
    center, extent = actor.get_actor_bounds(False)
    row = {"name": label, "center": [value / 100 for value in (center.x, center.y, center.z)],
           "extent": [value / 100 for value in (extent.x, extent.y, extent.z)]}
    if label.startswith("Forward windows / sealed envelope "):
        row["corners"] = [[point.x / 100, point.y / 100, point.z / 100]
                          for x in (-50, 50) for y in (-50, 50) for z in (-50, 50)
                          for point in [unreal.MathLibrary.transform_location(actor.get_actor_transform(),
                                                                              unreal.Vector(x, y, z))]]
    room_bounds.append(row)
audit = Path(unreal.Paths.project_saved_dir()) / "Automation/OrionInteriorRoomBounds.json"
audit.parent.mkdir(parents=True, exist_ok=True)
audit.write_text(json.dumps(room_bounds, indent=2), encoding="utf-8")

controller, = (actor for actor in scene if isinstance(actor, unreal.RecoveryBayLighting))
markers = {marker.get_path_name(): i for i, row in enumerate(controller.get_editor_property("guidance_rows"))
           for marker in row.get_editor_property("markers")}
lenses = {actor.get_path_name() for actor in controller.get_editor_property("fixture_lenses")}
assert len(markers) == 60

def editor_hidden(actor):
    return actor.get_editor_property("hidden")

groups = defaultdict(list)
materials_seen = set()

def add(component, transforms, chase=-1, alert=False, walk=False, hidden=False, door=False):
    mesh = component.get_editor_property("static_mesh")
    if not mesh:
        return
    materials = tuple(component.get_material(i) for i in range(len(mesh.get_editor_property("static_materials"))))
    key = (mesh.get_path_name(), tuple(m.get_path_name() if m else "" for m in materials), chase, alert, walk, hidden, door)
    groups[key].extend(transforms)
    materials_seen.update(material for material in key[1] if material)

lights = []
decals = []
shield_openings = []
crew_doors = []
interior_signs = []
floor_count = 0
terminal_placements = []
fighter_lifts = []
fighter_platforms = []
pilot_actor, = (actor for actor in scene if isinstance(actor, unreal.OrionIslandElevator)
                and actor.get_actor_label().endswith(" pilot elevator"))
pilot_lift = unreal.OrionLiftPlacement()
pilot_lift.set_editor_property("transform", pilot_actor.get_actor_transform())
pilot_lift.set_editor_property("travel", pilot_actor.get_editor_property("travel_centimeters"))
pilot_lift.set_editor_property("speed", pilot_actor.get_editor_property("speed_centimeters"))

def lift_part(component, parent_transform):
    part = unreal.OrionLiftPart()
    part.set_editor_property("mesh", component.get_editor_property("static_mesh"))
    part.set_editor_property("material", component.get_material(0))
    part.set_editor_property("transform",
        unreal.MathLibrary.make_relative_transform(component.get_world_transform(), parent_transform))
    part.set_editor_property("collision", component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION)
    return part

pilot_lift.set_editor_property("mechanism", [
    lift_part(pilot_actor.get_editor_property(name), pilot_actor.get_actor_transform())
    for name in ("platform", "lower_gate", "upper_gate", "cabin_door_port", "cabin_door_starboard")
])
platform_transform = pilot_actor.get_editor_property("platform").get_world_transform()
pilot_lift.set_editor_property("cabin", [
    lift_part(actor.get_component_by_class(unreal.StaticMeshComponent), platform_transform)
    for actor in scene if isinstance(actor, unreal.StaticMeshActor) and actor.get_attach_parent_actor() == pilot_actor
])

for actor in scene:
    hidden = editor_hidden(actor)
    label = actor.get_actor_label()
    if label == "Orion review starfield":
        continue
    if isinstance(actor, unreal.OrionReadyRoomTerminal):
        terminal = unreal.OrionTerminalPlacement()
        terminal.set_editor_property("transform", actor.get_actor_transform())
        terminal.set_editor_property("screen", actor.get_editor_property("screen"))
        terminal_placements.append(terminal)
        continue
    if isinstance(actor, unreal.PlayerStart):
        continue
    if label.startswith("Launch bulkhead / flight elevator ") and label.endswith(" platform"):
        fighter_lifts.append(actor.get_actor_location())
        fighter_platforms.append(actor.get_actor_bounds(False))
    if hidden and not isinstance(actor, unreal.StaticMeshActor):
        continue
    if isinstance(actor, unreal.OrionLaunchFloorPanels):
        component = actor.get_editor_property("panels")
        floor_count = component.get_instance_count()
        add(component, [component.get_instance_transform(i, True) for i in range(floor_count)])
    elif isinstance(actor, unreal.StaticMeshActor):
        if isinstance(actor.get_attach_parent_actor(), unreal.OrionIslandElevator):
            continue
        component = actor.get_component_by_class(unreal.StaticMeshComponent)
        walk = (actor.get_actor_enable_collision() and
                component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION and
                not label.endswith((" integrated desk", " integrated chair")))
        if label.startswith("Forward windows / ") and label.endswith("doorway head"):
            location = actor.get_actor_location()
            location.z -= 185
            crew_doors.append(unreal.Transform(location=location))
        if not hidden or walk:
            door = ("recovery style transfer door " in label or
                    "closed fighter door backing" in label)
            add(component, [actor.get_actor_transform()], markers.get(actor.get_path_name(), -1),
                (actor.get_path_name() in lenses or "alert hallway strip" in label), walk, hidden, door)
    elif isinstance(actor, unreal.FlightDeckShield):
        shield_openings.append(actor.get_actor_transform())
    elif isinstance(actor, unreal.PointLight):
        component = actor.get_component_by_class(unreal.PointLightComponent)
        light = unreal.OrionLaunchLight()
        light.set_editor_property("position", actor.get_actor_location())
        light.set_editor_property("intensity", component.get_editor_property("intensity"))
        light.set_editor_property("radius", component.get_editor_property("attenuation_radius"))
        light.set_editor_property("alert_light", "CeilingLens" in label)
        lights.append(light)
    elif isinstance(actor, unreal.TextRenderActor) and (label.startswith(("Forward windows / ", "Orion window decks / ")) or "crew locator" in label or "crew berth number" in label or label.endswith(("aft bypass sign", "aft doorway title", " GALLEY sign", " MEDBAY sign", " PILOT BERTHS sign", " CREW SERVICES sign"))):
        source = actor.get_component_by_class(unreal.TextRenderComponent)
        sign = unreal.OrionInteriorSign()
        sign.set_editor_property("transform", source.get_world_transform())
        sign.set_editor_property("text", source.get_editor_property("text"))
        sign.set_editor_property("size", source.get_editor_property("world_size"))
        interior_signs.append(sign)
    elif isinstance(actor, unreal.DecalActor):
        component = actor.get_component_by_class(unreal.DecalComponent)
        decal = unreal.OrionLaunchDecal()
        decal.set_editor_property("transform", component.get_world_transform())
        decal.set_editor_property("size", component.get_editor_property("decal_size"))
        decal.set_editor_property("material", component.get_decal_material())
        decals.append(decal)
    elif isinstance(actor, unreal.PersonnelSlidingDoor):
        if label.endswith("automatic crew bulkhead"):
            crew_doors.append(actor.get_actor_transform())
            continue
        leaf = actor.get_editor_property("leaf_mesh")
        add(leaf, [leaf.get_world_transform()])
    elif isinstance(actor, unreal.OrionIslandElevator) and actor != pilot_actor:
        for name in ("platform", "upper_gate"):
            part = actor.get_editor_property(name)
            add(part, [part.get_world_transform()], walk=name == "upper_gate")

platform = pilot_actor.get_editor_property("platform")
deck = platform.get_material(0).get_path_name()
collar_key = ("/Engine/BasicShapes/Cube.Cube", (deck,), -1, False, True, False, False)
materials_seen.add(deck)
for height in (-2034.1747, -234.1747):
    for x, y, dx, dy in ((69753, 0, 18, 342), (70147, 0, 18, 342),
                         (69950, -167, 376, 8), (69950, 167, 376, 8)):
        groups[collar_key].append(unreal.Transform(location=unreal.Vector(x,y,height-10),
                                                   scale=unreal.Vector(dx/100,dy/100,.20)))

materials_seen.update(controller.get_editor_property(name).get_path_name() for name in
                      ("normal_lens_material", "recovery_lens_material", "idle_guidance_material", "pulse_guidance_material"))
assert levels.load_level("/Game/ThirdPerson/Maps/OrionCenterIslandFurnishings")
for actor in actors.get_all_level_actors():
    if isinstance(actor, unreal.StaticMeshActor) and not editor_hidden(actor):
        add(actor.get_component_by_class(unreal.StaticMeshComponent), [actor.get_actor_transform()])

assert floor_count == 7412
assert sum(len(transforms) for key, transforms in groups.items() if key[-1]) == 10
assert all(len(group) == 2 for key, group in groups.items() if key[2] >= 0)
assert any("SM_OrionHullForwardWindows" in key[0] for key in groups)
assert any("/OrionMarsOperations/" in key[0] and "OfficeDesk" in key[0] for key in groups), "furnishings not loaded"
base_materials = set()
for path in sorted(materials_seen):
    material = assets.load_asset(path)
    while isinstance(material, unreal.MaterialInstanceConstant):
        material = material.get_editor_property("parent")
    if isinstance(material, unreal.Material):
        base_materials.add(material.get_path_name())
for path in sorted(base_materials):
    material = assets.load_asset(path)
    if not material.get_editor_property("used_with_instanced_static_meshes"):
        material.set_editor_property("used_with_instanced_static_meshes", True)
        unreal.MaterialEditingLibrary.recompile_material(material)
        assert assets.save_loaded_asset(material)
entries = []
for (mesh, materials, row, alert, walk, hidden, door), transforms in sorted(groups.items()):
    group = unreal.OrionLaunchMeshGroup()
    group.set_editor_property("mesh", assets.load_asset(mesh))
    group.set_editor_property("materials", [assets.load_asset(path) if path else None for path in materials])
    group.set_editor_property("transforms", transforms)
    group.set_editor_property("chase_row", row)
    group.set_editor_property("alert_lens", alert)
    group.set_editor_property("walk_collision", walk)
    group.set_editor_property("hidden", hidden)
    group.set_editor_property("transfer_door", door)
    entries.append(group)
path = DEST+"/"+NAME
if assets.does_asset_exist(path):
    layout = assets.load_asset(path)
else:
    factory = unreal.DataAssetFactory()
    factory.set_editor_property("data_asset_class", unreal.OrionLaunchBayLayout)
    layout = unreal.AssetToolsHelpers.get_asset_tools().create_asset(NAME, DEST, unreal.OrionLaunchBayLayout, factory)
assert layout
assert lights and decals and len(shield_openings) == 2
assert len(terminal_placements) in (6, 7) and len(fighter_lifts) == 4 and player_start
data_path = Path(unreal.Paths.project_content_dir()) / "GameData/FlightDecks/Orion.json"
starts = json.loads(data_path.read_text(encoding="utf-8"))["fighter_starts"]
assert {(point["deck_index"], point["slot_index"]) for point in starts} == {
    (0, 0), (0, 1), (1, 0), (1, 1)}
for center, extent in fighter_platforms:
    assert sum(abs(point["x"] - center.x) < extent.x and
               abs(point["y"] - center.y) < extent.y and
               abs(point["z"] - center.z - extent.z) < 1
               for point in starts) == 1, center
layout.set_editor_property("mesh_groups", entries)
layout.set_editor_property("lights", lights)
layout.set_editor_property("decals", decals)
layout.set_editor_property("shield_openings", shield_openings)
layout.set_editor_property("terminals", terminal_placements)
layout.set_editor_property("fighter_lift_positions", fighter_lifts)
layout.set_editor_property("pilot_lift", pilot_lift)
assert len(crew_doors) == 25
layout.set_editor_property("crew_bulkhead_doors", crew_doors)
assert len(interior_signs) >= 3
layout.set_editor_property("interior_signs", interior_signs)
layout.set_editor_property("ready_room_spawn", player_start)
assert assets.save_loaded_asset(layout)
unreal.log(f"ORION_LIVE_LAYOUT_READY {len(entries)} groups, {sum(map(len,groups.values()))} transforms, {floor_count} floor panels")
