"""Create an editable, two-deck Orion window-room review from the ready-room level."""
import unreal

BASE_MAP = "/Game/ThirdPerson/Maps/OrionReadyRoomReview"
REVIEW_MAP = "/Game/ThirdPerson/Maps/OrionWindowDeckReview"
PREFIX = "Orion window decks / "
MEZZANINE_Z = -2.341747139
DECK_RISE = 4.2
CATWALK_Y = 83.0
REAR_GLASS_X = 701.55
CREW_BULKHEAD_X = 665.2
HULL_CLEAR_Y = 204.0

assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)


def require(path):
    value = assets.load_asset(path)
    assert value, f"Missing review asset: {path}"
    return value


def at(x, y, z):
    return unreal.Vector(x * 100, y * 100, (MEZZANINE_Z + z) * 100)


def box(name, x, y, z, dx, dy, dz, material, collision=True):
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, at(x, y, z))
    actor.set_actor_label(PREFIX + name)
    actor.set_actor_scale3d(unreal.Vector(dx, dy, dz))
    mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(require("/Engine/BasicShapes/Cube"))
    mesh.set_material(0, material)
    mesh.set_collision_profile_name("BlockAll" if collision else "NoCollision")
    return actor


def split_y(actor, openings):
    center = actor.get_actor_location()
    size = actor.get_actor_scale3d()
    low, high = center.y / 100 - size.y / 2, center.y / 100 + size.y / 2
    if not any(a < high and b > low for a, b in openings):
        return False
    segments = [(low, high)]
    for a, b in openings:
        segments = [(left, right) for lo, hi in segments
                    for left, right in ((lo, min(a, hi)), (max(b, lo), hi))
                    if right - left > .005]
    material = actor.get_component_by_class(unreal.StaticMeshComponent).get_material(0)
    for lo, hi in segments:
        box(actor.get_actor_label() + " return", center.x / 100, (lo + hi) / 2,
            center.z / 100 - MEZZANINE_Z, size.x, hi - lo, size.z, material,
            actor.get_actor_enable_collision())
    assert actors.destroy_actor(actor)
    return True


def sign(name, x, y, z, yaw):
    actor = actors.spawn_actor_from_class(unreal.TextRenderActor, at(x, y, z), unreal.Rotator(yaw=yaw))
    actor.set_actor_label(PREFIX + name)
    text = actor.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(name)
    text.set_world_size(27.0)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    text.set_text_render_color(unreal.Color(155, 220, 232, 255))


def light(name, x, y, z):
    actor = actors.spawn_actor_from_class(unreal.PointLight, at(x, y, z))
    actor.set_actor_label(PREFIX + name)
    lamp = actor.get_component_by_class(unreal.PointLightComponent)
    lamp.set_intensity(850)
    lamp.set_attenuation_radius(850)
    lamp.set_cast_shadows(False)


def furniture(name, path, x, y, z, yaw=0):
    mesh = require(path)
    bounds = mesh.get_bounds()
    up = (bounds.box_extent.z - bounds.origin.z) / 100
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, at(x, y, z + up), unreal.Rotator(yaw=yaw))
    actor.set_actor_label(PREFIX + name)
    actor.get_component_by_class(unreal.StaticMeshComponent).set_static_mesh(mesh)
    actor.get_component_by_class(unreal.StaticMeshComponent).set_collision_profile_name("BlockAll")


def add_side(side, deck, steel, glass, lens):
    label = "PORT" if side < 0 else "STARBOARD"
    y = side * CATWALK_Y

    def part(name, x, offset, z, dx, dy, dz, material=steel, collision=True):
        box(label + " " + name, x, side * offset, z, dx, dy, dz, material, collision)

    # Level landings connect the mezzanine glass and the split crew bulkhead.
    part("catwalk deck", (REAR_GLASS_X + 665.5) / 2, CATWALK_Y, -.18,
         REAR_GLASS_X - 665.5, 5.0, .36, deck)
    part("catwalk threshold", 665.2, CATWALK_Y, -.18, .60, 5.0, .36, deck)
    part("crew junction floor", 655.5, CATWALK_Y, -.18, 18.8, 5.0, .36, deck)
    for edge in (-1, 1):
        for i in range(6):
            length = (REAR_GLASS_X - 665.5) / 6
            x = 665.5 + (i + .5) * length
            part("catwalk glass", x, CATWALK_Y + edge * 2.5, 2.25, length, .10, 4.5, glass)
            part("catwalk mullion", x - length / 2, CATWALK_Y + edge * 2.5,
                 2.25, .14, .16, 4.5, steel, False)
        part("catwalk headrail", 683.525, CATWALK_Y + edge * 2.5, 4.40, 36.05, .20, .14)
    for x in (671, 683, 695):
        part("catwalk light strip", x, CATWALK_Y, 4.39, 8.0, .21, .08, lens, False)
        light(label + " catwalk light", x, y, 4.22)
    sign(label + " WINDOW DECKS", 698, y, 3.4, 0)

    # Outboard access corridor. The hull probe measured +/-210 m or more here.
    part("outboard passage deck", 654, 135.5, -.18, 5, 100, .36, deck)
    part("outboard passage ceiling", 654, 135.5, 3.75, 5.3, 100, .24)
    for x in (651.5, 656.5):
        part("outboard passage wall", x, 135.5, 1.75, .18, 100, 3.5)
    part("junction aft guard", 646.1, CATWALK_Y, 1.75, .20, 5.0, 3.5)
    part("junction inboard guard", 655.5, 80.5, 1.75, 18.8, .20, 3.5)
    for x, width in ((648.8, 5.4), (661.0, 9.0)):
        part("junction outboard guard", x, 85.5, 1.75, width, .20, 3.5)
    for offset in (96, 110, 124, 138, 152, 166, 180):
        part("outboard passage light strip", 654, offset, 3.60, .32, 5, .08, lens, False)
        light(label + " outboard passage light", 654, side * offset, 3.39)

    # Reserve independent rows of openings in the outboard wall on both decks.
    room_x0, room_x1 = 632.0, 669.0
    room_y0, room_y1 = 185.5, HULL_CLEAR_Y
    def panel(name, x0, x1, y0, y1, top, material=deck):
        part(name, (x0 + x1) / 2, (y0 + y1) / 2, top - .18,
             x1 - x0, y1 - y0, .36, material)
    panel("lower deck room floor", room_x0, room_x1, room_y0, room_y1, 0)
    # Frame a hole in the upper floor around the lower-to-upper stair.
    stair_x0, stair_x1, stair_y0, stair_y1 = 642.8, 650.0, 189.55, 192.45
    for x0, x1, y0, y1 in ((room_x0, stair_x0, room_y0, room_y1),
                            (stair_x1, room_x1, room_y0, room_y1),
                            (stair_x0, stair_x1, room_y0, stair_y0),
                            (stair_x0, stair_x1, stair_y1, room_y1)):
        panel("upper deck room floor", x0, x1, y0, y1, DECK_RISE)
    for index in range(24):
        width = (stair_x1 - stair_x0) / 24
        top = (index + 1) * DECK_RISE / 24
        x = stair_x1 - (index + .5) * width
        part("interdeck stair tread", x, 191.0, top / 2, width, 2.70, top, deck)
    for edge in (stair_y0, stair_y1):
        part("upper stair opening rail", (stair_x0 + stair_x1) / 2, edge,
             DECK_RISE + .55, stair_x1 - stair_x0, .10, 1.10, glass)
    part("upper stair end rail", stair_x1, 191.0, DECK_RISE + .55, .10, 2.90, 1.10, glass)

    for index, floor in enumerate((0.0, DECK_RISE), 1):
        room = f"DECK {index}  " + ("CREW LOUNGE" if index == 1 else "OBSERVATION")
        for x in (room_x0, room_x1):
            part(room + " end wall", x, (room_y0 + room_y1) / 2, floor + 1.9,
                 .24, room_y1 - room_y0, 3.8)
        part(room + " outboard backing", (room_x0 + room_x1) / 2, room_y1, floor + 1.9,
             room_x1 - room_x0, .30, 3.8)
        spans = ((room_x0, 651.5), (656.5, room_x1)) if index == 1 else ((room_x0, room_x1),)
        for x0, x1 in spans:
            part(room + " inboard wall", (x0 + x1) / 2, room_y0, floor + 1.9,
                 x1 - x0, .24, 3.8)
        if index == 2:
            panel(room + " ceiling", room_x0, room_x1, room_y0, room_y1, floor + 4.10, steel)
        for x in (637, 646, 655, 664):
            part(room + " future glazing bay", x, room_y1 - .23, floor + 1.85,
                 6.0, .06, 1.25, glass, False)
            part(room + " light strip", x, 197.0, floor + 3.70, 5.7, .25, .08, lens, False)
            light(label + " " + room + " light", x, side * 197.0, floor + 3.49)
        sign(label + " " + room, 655, side * 202.9, floor + 2.85, -side * 90)

    pack = "/Game/SciFiOrionMarsLivingQuarters/Meshes/FurnitureMeshes/"
    furniture(label + " lounge table", pack + "SM_Table_B", 660, side * 198.5, 0)
    furniture(label + " lounge chair", pack + "SM_Chair_Dinning", 660, side * 196.6, 0, side * 90)
    furniture(label + " lounge sofa", pack + "SM_Sofa_V008", 636.0, side * 199.5, 0, -side * 90)
    furniture(label + " observation bench", pack + "SM_Sofa_V008", 653, side * 198.5, DECK_RISE, side * 90)
    furniture(label + " observation table", pack + "SM_CoffeeTable_A", 657, side * 198.5, DECK_RISE)


def build():
    assert not assets.does_asset_exist(REVIEW_MAP), "Review already exists; preserve the editable map."
    assert levels.new_level_from_template(REVIEW_MAP, BASE_MAP), REVIEW_MAP
    deck = require("/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate")
    glass = require("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass")
    lens = require("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens")
    scene = actors.get_all_level_actors()
    rear = [actor for actor in scene if isinstance(actor, unreal.StaticMeshActor)
            and actor.get_actor_label().endswith(("mezzanine rear glass", "mezzanine rear mullion",
                                                 "mezzanine sill", "mezzanine head rail"))]
    wall = [actor for actor in scene if isinstance(actor, unreal.StaticMeshActor)
            and actor.get_actor_label().endswith("plain aft bulkhead")]
    assert rear and len(wall) == 2, (len(rear), len(wall))
    steel = wall[0].get_component_by_class(unreal.StaticMeshComponent).get_material(0)
    openings = [(center - 2.52, center + 2.52) for center in (-CATWALK_Y, CATWALK_Y)]
    assert sum(split_y(actor, openings) for actor in rear) >= 2
    assert sum(split_y(actor, openings) for actor in wall) == 2
    for side in (-1, 1):
        add_side(side, deck, steel, glass, lens)
    assert levels.save_current_level()
    unreal.log("ORION_WINDOW_DECK_REVIEW two outboard catwalks, four rooms, two walkable stairs")


build()
