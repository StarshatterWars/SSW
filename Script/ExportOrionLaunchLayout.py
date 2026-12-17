"""Bake the loaded Orion review level into the carrier-local layout used in play."""
from collections import defaultdict
from math import isfinite
import json
from pathlib import Path

import unreal


def is_mounted_interior_sign(actor):
    """Allow text on physical interior fixtures, never loose wall lettering."""
    folder = str(actor.get_folder_path())
    label = actor.get_actor_label()
    return (
        (folder in ("Orion live Deck 11 crossovers","Orion Deck 11 straight entrance","Orion Deck 11 finished spine"))
        or (folder in {"Orion Deck 11 starboard stairwell", "Orion Deck 11 port stairwell"} and label == "Deck 10 stairwell panel text")
        or (folder == "Orion frame corridor markings/Headers" and label == "Frame access header text")
        or (folder == "Orion Deck 11 corridor finishes/Frame headers" and label == "Deck 11 header text")
        or (folder == "Orion Deck 11 approved room shells" and label.endswith(" / identifier"))
        or (folder == "Orion Deck 10 replacement" and label in ("Deck 10 room identifier", "Deck 10 frame header"))
        or (folder.startswith("Orion installed deck packs/") and label in ("Room identifier", "Frame identifier"))
        or (folder == "Orion interior consistency" and label == "Square wayfinding text")
        or (folder == "Orion accommodation position indicators" and label.endswith(" text"))
        or (folder == "Orion Deck 11 connector quarters" and label == "Officer quarters plate text")
        or (folder == "Orion officer berth plates" and label == "Officer berth plate text")
        or (folder == "Orion vertical bridge lift" and label == "Bridge lift panel text")
        or (folder.startswith("Orion command staterooms/") and label == "Stateroom sign")
        or (folder.startswith("Orion recreation lounge furnishings/")
            and label.startswith("Fleet portrait caption "))
    )


def export_layout(player_start):
    DEST = "/Game/Models/Orion/LaunchBay"
    NAME = "DA_OrionLaunchBay"
    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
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
        component = actor.get_component_by_class(unreal.StaticMeshComponent)
        mesh = component.get_editor_property("static_mesh")
        if label.startswith("Forward windows / sealed envelope ") and mesh and mesh.get_name() == "Cube":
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
    door_panels = []
    interior_signs = []
    quarters = []
    floor_count = 0
    terminal_placements = []
    cabinet_doors = []
    beds = []
    seats = []
    popup_seats = defaultdict(list)
    authored_poses = {"Sit": [], "Sleep": []}
    furniture_poses = {"Sit": [], "Sleep": []}
    for actor in scene:
        if isinstance(actor, unreal.OrionPoseAnchorActor):
            action = str(actor.get_editor_property("pose_action"))
            if action in authored_poses:
                authored_poses[action].append(actor.get_actor_transform())
        if isinstance(actor, unreal.ChairActor):
            linked = actor.get_editor_property("linked_terminal")
            if linked:
                popup_seats[linked.get_path_name()].append(actor.get_actor_transform())
    corridor_sections = []
    fighter_lifts = []
    fighter_platforms = []
    pilot_actor, = (actor for actor in scene if isinstance(actor, unreal.OrionIslandElevator)
                    and actor.get_actor_label().endswith(" pilot elevator"))
    def lift_part(component, parent_transform):
        part = unreal.OrionLiftPart()
        part.set_editor_property("mesh", component.get_editor_property("static_mesh"))
        part.set_editor_property("material", component.get_material(0))
        part.set_editor_property("transform",
            unreal.MathLibrary.make_relative_transform(component.get_world_transform(), parent_transform))
        part.set_editor_property("collision", component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION)
        return part

    def lift_placement(lift):
        placement = unreal.OrionLiftPlacement()
        transform = lift.get_actor_transform()
        placement.set_editor_property("transform", transform)
        placement.set_editor_property("travel", lift.get_editor_property("travel_centimeters"))
        placement.set_editor_property("speed", lift.get_editor_property("speed_centimeters"))
        if isinstance(lift, unreal.OrionLiftActor):
            placement.set_editor_property("stops", lift.get_editor_property("stops"))
            placement.set_editor_property("cabin_name", lift.get_editor_property("cabin_name"))
        placement.set_editor_property("mechanism", [
            lift_part(lift.get_editor_property(name), transform)
            for name in ("platform", "lower_gate", "upper_gate", "cabin_door_port", "cabin_door_starboard")
        ])
        platform_transform = lift.get_editor_property("platform").get_world_transform()
        placement.set_editor_property("cabin", [
            lift_part(actor.get_component_by_class(unreal.StaticMeshComponent), platform_transform)
            for actor in scene if isinstance(actor, unreal.StaticMeshActor) and actor.get_attach_parent_actor() == lift
        ])
        return placement

    personnel_elevators = [actor for actor in scene if isinstance(actor, unreal.OrionIslandElevator)
                           and (actor.get_actor_label() in ("Enlisted personnel lift", "Bridge mezzanine personnel lift")
                                or str(actor.get_folder_path()) == "Orion accommodations lifts"
                                or (isinstance(actor, unreal.OrionLiftActor)
                                    and str(actor.get_editor_property("cabin_name")) in
                                    ("PORT FREIGHT LIFT", "STARBOARD FREIGHT LIFT")))]
    pilot_lift = lift_placement(pilot_actor)
    personnel_lifts = [lift_placement(lift) for lift in personnel_elevators]

    visible_doors = sum(isinstance(actor, unreal.PersonnelSlidingDoor) and not editor_hidden(actor)
                        and not str(actor.get_folder_path()).startswith("Orion forward deck reservations")
                        for actor in scene)

    for actor in scene:
        hidden = editor_hidden(actor)
        label = actor.get_actor_label()
        if label == "Orion review starfield" or str(actor.get_folder_path()).startswith(
                "Orion forward deck reservations"):
            continue
        if isinstance(actor, unreal.OrionOfficerQuarters):
            placement = unreal.OrionQuartersPlacement()
            placement.set_editor_property("room_class", actor.get_class())
            placement.set_editor_property("unfurnished", actor.actor_has_tag(unreal.Name("OrionUnfurnished")))
            placement.set_editor_property("transform", actor.get_actor_transform())
            props = actor.get_editor_property("furnishings")
            defaults = unreal.get_default_object(actor.get_class()).get_editor_property("furnishings")
            if list(props) != list(defaults):
                placement.set_editor_property("furnishings", props)
            quarters.append(placement)
            continue
        if isinstance(actor, unreal.ChairActor):
            if not actor.get_editor_property("linked_terminal"):
                seats.append(actor.get_actor_transform())
            continue
        if isinstance(actor, unreal.OrionBedActor):
            beds.append(actor.get_actor_transform())
            continue
        if isinstance(actor, unreal.OrionCabinetDoorActor):
            leaf = actor.get_editor_property('leaf')
            mesh = leaf.get_editor_property('static_mesh')
            if mesh:
                extent = actor.get_editor_property('closed_collision_extent')
                cabinet_doors.append((actor.get_actor_transform(),
                    unreal.MathLibrary.make_relative_transform(leaf.get_world_transform(),actor.get_actor_transform()),
                    mesh.get_path_name(),actor.get_editor_property('swing_degrees'),
                    unreal.Vector(extent.x,extent.y,extent.z)))
            continue
        if isinstance(actor, unreal.OrionCorridorSectionActor):
            authored = actor.get_editor_property('section')
            # Copy values before switching levels and resolving the permanent asset references.
            fields = {field: authored.get_editor_property(field)
                      for field in ('section_id','length','width','height','use_existing_structure')}
            fields['transform'] = actor.get_actor_transform()
            materials = {}
            for field in ('structure_material','ceiling_material','normal_guide','yellow_guide','red_guide'):
                material = authored.get_editor_property(field)
                if material:
                    path = material.get_path_name()
                    materials[field] = path
                    materials_seen.add(path)
            corridor_sections.append((fields,materials))
            continue
        if isinstance(actor, unreal.OrionReadyRoomTerminal):
            terminal = unreal.OrionTerminalPlacement()
            terminal.set_editor_property("transform", actor.get_actor_transform())
            terminal.set_editor_property("screen", actor.get_editor_property("screen"))
            terminal.set_editor_property("display_only", actor.get_editor_property("display_only"))
            terminal.set_editor_property("display_range", actor.get_editor_property("display_range"))
            terminal.set_editor_property("popup_seats", popup_seats.get(actor.get_path_name(), []))
            if isinstance(actor, unreal.DirectionalPanelActor):
                terminal.set_editor_property("panel_id", actor.get_editor_property("panel_id"))
                terminal.set_editor_property("wayfinding_pages", actor.get_editor_property("wayfinding_pages"))
            terminal_placements.append(terminal)
            continue
        if isinstance(actor, unreal.PlayerStart):
            continue
        if label.startswith("Launch bulkhead / flight elevator ") and label.endswith(" platform"):
            fighter_lifts.append(actor.get_actor_location())
            fighter_platforms.append(actor.get_actor_bounds(False))
        floor_support = actor.actor_has_tag(unreal.Name("OrionDeckCollisionSupport"))
        if hidden and not isinstance(actor, unreal.StaticMeshActor) and not floor_support:
            continue
        if isinstance(actor, unreal.OrionLaunchFloorPanels):
            component = actor.get_editor_property("panels")
            count = component.get_instance_count()
            transforms = [component.get_instance_transform(i, True) for i in range(count)]
            if floor_support:
                add(component, transforms, walk=True, hidden=True)
            elif actor.actor_has_tag(unreal.Name("OrionDeckPackWalls")):
                add(component, transforms, walk=True)
            elif actor.actor_has_tag(unreal.Name("OrionDeckBand")):
                add(component, transforms, door=actor.actor_has_tag(unreal.Name("OrionTransferDoorBand")))
            else:
                floor_count = count
                add(component, transforms)
        elif isinstance(actor, unreal.StaticMeshActor):
            if isinstance(actor.get_attach_parent_actor(), unreal.OrionIslandElevator):
                continue
            component = actor.get_component_by_class(unreal.StaticMeshComponent)
            walk = (actor.get_actor_enable_collision() and
                    component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION and
                    not label.startswith("Orion hull with ") and
                    not label.endswith((" integrated desk", " integrated chair")))
            if label.startswith("Forward windows / ") and label.endswith("doorway head"):
                location = actor.get_actor_location()
                location.z -= 185
                crew_doors.append(unreal.Transform(location=location))
            if not hidden or walk:
                mesh = component.get_editor_property("static_mesh")
                action = str(unreal.OrionPoseAnchorActor.get_furniture_pose(mesh))
                if (not hidden and action in furniture_poses
                        and not (action == "Sleep" and "bedframe" in mesh.get_name().lower())):
                    center, extent = actor.get_actor_bounds(False)
                    anchor = unreal.OrionPoseAnchorActor.get_furniture_pose_anchor(
                        mesh, actor.get_actor_transform(), center.z - extent.z)
                    furniture_poses[action].append(anchor)
                door = ("recovery style transfer door " in label or
                        "closed fighter door backing" in label)
                add(component, [actor.get_actor_transform()], markers.get(actor.get_path_name(), -1),
                    (actor.get_path_name() in lenses or "alert hallway strip" in label), walk, hidden, door)
        elif (isinstance(actor, unreal.OrionCorridorPanel)
              and str(actor.get_folder_path()) in ("Orion corridor ceiling kit", "Orion live Deck 11 crossovers",
                                                    "Orion frame corridor windows", "Orion corridor bulkheads")):
            live_crossover = str(actor.get_folder_path()) == "Orion live Deck 11 crossovers"
            if (live_crossover or str(actor.get_folder_path()) == "Orion corridor bulkheads") and (actor.get_editor_property("has_door")
                                   or actor.get_editor_property("has_double_door")):
                mount = actor.get_editor_property("door_mount")
                offset = mount.translation
                assert all(isfinite(v) and abs(v) < 1000 for v in (offset.x,offset.y,offset.z)), actor.get_actor_label()
                panel = unreal.OrionDoorPanelPlacement()
                panel.set_editor_property("panel_class", actor.get_class())
                panel.set_editor_property("transform", actor.get_actor_transform())
                for key in ("door_type", "door_mount", "door_label", "stripe_material", "has_window", "has_double_door", "normally_open",
                            "has_picture", "picture_type", "show_deck_indicator", "deck_indicator_text"):
                    panel.set_editor_property(key, actor.get_editor_property(key))
                door_panels.append(panel)
                continue
            for component in actor.get_components_by_class(unreal.StaticMeshComponent):
                if component.is_visible():
                    walk = (live_crossover or str(actor.get_folder_path()) == "Orion frame corridor windows") and component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION
                    add(component, [component.get_world_transform()], walk=walk)
            for label_component in actor.get_components_by_class(unreal.TextRenderComponent):
                if label_component.is_visible():
                    sign = unreal.OrionInteriorSign()
                    sign.set_editor_property("transform", label_component.get_world_transform())
                    sign.set_editor_property("text", label_component.get_editor_property("text"))
                    sign.set_editor_property("size", label_component.get_editor_property("world_size"))
                    interior_signs.append(sign)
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
        elif (isinstance(actor, unreal.TextRenderActor)
              and is_mounted_interior_sign(actor)):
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
            crew_doors.append(actor.get_actor_transform())
        elif (isinstance(actor, unreal.OrionIslandElevator) and actor != pilot_actor
              and actor not in personnel_elevators):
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
    assert sum(len(transforms) for key, transforms in groups.items()
               if key[-1] and not any('/M_OrionDeckBand' in material for material in key[1])) == 10
    assert all(len(group) == 2 for key, group in groups.items() if key[2] >= 0)
    assert any(any(name in key[0] for name in ("SM_OrionHullForwardWindows", "SM_OrionHullThreeLevelBridge",
                                               "OrionHullDeck14SeamRepair", "OrionHullTwoDorsalWindows", "OrionHullCommandWindows")) for key in groups)
    assert any("/OrionMarsOperations/" in key[0] and "OfficeDesk" in key[0] for key in groups), "furnishings not loaded"
    base_materials = set()
    for path in sorted(materials_seen):
        material = assets.load_asset(path)
        while isinstance(material, unreal.MaterialInstanceConstant):
            material = material.get_editor_property("parent")
        if isinstance(material, unreal.Material) and material.get_path_name().startswith("/Game/"):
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
    ready_room_count = sum(not terminal.get_editor_property("display_only") for terminal in terminal_placements)
    assert ready_room_count in (6, 7) and len(fighter_lifts) == 4 and player_start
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
    sections = []
    for fields,materials in corridor_sections:
        section = unreal.OrionCorridorSection()
        for field,value in fields.items():
            section.set_editor_property(field,value)
        for field,asset_path in materials.items():
            section.set_editor_property(field,assets.load_asset(asset_path))
        sections.append(section)
    layout.set_editor_property("corridor_sections", sections)
    layout.set_editor_property("fighter_lift_positions", fighter_lifts)
    layout.set_editor_property("pilot_lift", pilot_lift)
    layout.set_editor_property("personnel_lifts", personnel_lifts)
    from PackOrionInteriorSections import pack_interior
    pack_interior(layout, quarters, interior_signs)
    assert len(crew_doors) == 20 + visible_doors, (len(crew_doors), visible_doors)
    unreal.log(f"ORION_PERSONNEL_DOORS_BAKED count={len(crew_doors)} authored={visible_doors}")
    cabinets = []
    for hinge,leaf,mesh_path,swing,collision in cabinet_doors:
        placement = unreal.OrionCabinetDoorPlacement()
        placement.set_editor_property('hinge',hinge)
        placement.set_editor_property('leaf',leaf)
        placement.set_editor_property('mesh',assets.load_asset(mesh_path))
        placement.set_editor_property('swing_degrees',swing)
        placement.set_editor_property('closed_collision_extent',collision)
        cabinets.append(placement)
    layout.set_editor_property("cabinet_doors", cabinets)
    for action, target in (("Sit", seats), ("Sleep", beds)):
        authored = authored_poses[action]
        for anchor in furniture_poses[action]:
            point = anchor.translation
            if any((pose.translation - point).length() < 100 for pose in authored):
                continue
            target.append(anchor)
    unreal.log(f"ORION_FURNITURE_POSES chairs={len(seats)} beds={len(beds)}")
    layout.set_editor_property("beds", beds)
    layout.set_editor_property("seats", seats)
    layout.set_editor_property("crew_bulkhead_doors", crew_doors)
    layout.set_editor_property("door_panels", door_panels)
    layout.set_editor_property("interior_signs", interior_signs)
    layout.set_editor_property("ready_room_spawn", player_start)
    assert assets.save_loaded_asset(layout, False)
    unreal.log(f"ORION_LIVE_LAYOUT_READY {len(entries)} groups, {sum(map(len,groups.values()))} transforms, {floor_count} floor panels")
