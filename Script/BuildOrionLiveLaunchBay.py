"""Bake the normal launch review and its editable furnishings into Orion-local presentation data."""
from collections import defaultdict
import json
from pathlib import Path
import unreal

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
    mesh = assets.load_asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/Fenris_Corridor_StairStep_01_001")
    assert mesh
    bounds = mesh.get_bounds()
    for actor in actors.get_all_level_actors():
        if not isinstance(actor, unreal.StaticMeshActor):
            continue
        label = actor.get_actor_label()
        if label.startswith(prefix):
            assert actors.destroy_actor(actor)
            continue
        window_stair = label.startswith(("Forward windows / stair ", "Forward windows / access stair "))
        interdeck_stair = label.startswith("Orion window decks / ") and " interdeck stair tread" in label
        if not ((window_stair and label.rsplit(" ", 1)[-1].isdigit()) or interdeck_stair):
            continue

        # Keep the existing riser for walking collision and fit the pack tread at its top.
        center, extent = actor.get_actor_bounds(False)
        thickness = min(16., 2 * extent.z)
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
assert levels.save_current_level()
scene = actors.get_all_level_actors()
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
