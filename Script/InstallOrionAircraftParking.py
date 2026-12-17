"""Install the berth atlas in the Orion review map and the runtime layout."""
import json
from collections import Counter, defaultdict
from pathlib import Path

import unreal as u

ROOT = Path(u.Paths.project_dir())
DATA = json.loads((ROOT / "Content/GameData/FlightDecks/OrionBerths.json").read_text())
FOLDER = "Orion aft aircraft parking"
LOWER_Z = -5500.0
UPPER_Z = -4265.0
SLAB_DEPTH = 33.0
MESH_PATHS = {
    "Falcon": "Falcon/Falcon", "Stormhawk": "Stormhawk/Storm",
    "Thunderbolt": "Thunderbolt/Thunderbolt", "Zodiac": "Zodiac/SM_Zodiac",
}
MAP = "/Game/ThirdPerson/Maps/OrionCentralCoreReview"
LAYOUT = "/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay"
FUEL_PATH = "/Game/Models/Orion/Equipment/LowerDeckIndustrial/SM_OrionFuelServiceStand"


def load_fuel_stand(assets, verify_only):
    if "-ReimportOrionFuel" in u.SystemLibrary.get_command_line() or not assets.does_asset_exist(FUEL_PATH):
        assert not verify_only or assets.does_asset_exist(FUEL_PATH)
        task = u.AssetImportTask()
        task.filename = str(ROOT/"ArtSource/GameFBX/OrionEquipment/LowerDeckIndustrial/SM_OrionFuelServiceStand.fbx")
        task.destination_path = FUEL_PATH.rsplit("/", 1)[0]
        task.automated = True
        task.save = True
        task.replace_existing = True
        options = u.FbxImportUI()
        options.import_mesh = True
        options.import_as_skeletal = False
        options.import_materials = True
        options.import_textures = False
        options.static_mesh_import_data.auto_generate_collision = True
        task.options = options
        u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = assets.load_asset(FUEL_PATH)
    assert isinstance(mesh, u.StaticMesh)
    return mesh


def volume(mesh, transform):
    bounds = mesh.get_bounding_box()
    points = [transform.transform_location(u.Vector(x, y, z))
              for x in (bounds.min.x, bounds.max.x)
              for y in (bounds.min.y, bounds.max.y)
              for z in (bounds.min.z, bounds.max.z)]
    return tuple(min(getattr(p, axis) for p in points) for axis in "xyz") + tuple(
        max(getattr(p, axis) for p in points) for axis in "xyz")


def overlaps(a, b):
    return all(a[i] < b[i + 3] - .05 and a[i + 3] > b[i] + .05 for i in range(3))


def box_transform(footprint, bottom, top):
    x0, y0, x1, y1 = footprint
    return u.Transform(location=u.Vector(50*(x0+x1), 50*(y0+y1), (bottom+top)/2),
                       scale=u.Vector(x1-x0, y1-y0, (top-bottom)/100))


def placed(mesh, footprint, floor, yaw, scale):
    x0, y0, x1, y1 = [v*100 for v in footprint]
    rotation = u.Rotator(yaw=yaw)
    center = u.Vector((x0+x1)/2, (y0+y1)/2, floor)
    transform = u.Transform(location=center, rotation=rotation, scale=scale)
    a, b, c, d, e, _ = volume(mesh, transform)
    transform.translation = center + u.Vector(center.x-(a+d)/2, center.y-(b+e)/2, floor-c)
    a, b, c, d, e, _ = volume(mesh, transform)
    assert x0+.05 < a < d < x1-.05 and y0+.05 < b < e < y1-.05, footprint
    assert abs(c-floor)<.05
    return transform


def is_old_zodiac(mesh, transform, zodiac):
    if mesh != zodiac:
        return False
    a, b, c, d, e, _ = volume(mesh, transform)
    return abs((a+d)/2-8800)<1 and abs(abs((b+e)/2)-6100)<1 and abs(c+5499.55)<1


def install(verify_only):
    levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
    layout = assets.load_asset(LAYOUT)
    meshes = {name: assets.load_asset("/Game/Models/"+path) for name, path in MESH_PATHS.items()}
    cube = assets.load_asset("/Engine/BasicShapes/Cube")
    steel = assets.load_asset("/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel")
    fuel = load_fuel_stand(assets, verify_only)
    assert layout and cube and steel and all(meshes.values())
    assert DATA["tiers"] == 2
    groups = list(layout.get_editor_property("mesh_groups"))
    assert levels.load_level(MAP)
    scene = actors.get_all_level_actors()
    old_folder = "Orion Deck 14 parked aircraft"
    samples = {}
    for actor in scene:
        if str(actor.get_folder_path()) in (old_folder, FOLDER) and isinstance(actor, u.StaticMeshActor):
            samples[actor.static_mesh_component.static_mesh] = actor.get_actor_scale3d()
    assert all(meshes[name] in samples for name in MESH_PATHS if name != "Zodiac")

    additions = defaultdict(list)
    aircraft = {}
    parking_volumes = []
    reserved = []

    def add(label, mesh, transform, material=None):
        additions[(mesh, material)].append((label, transform))

    def mirror_footprint(bounds, mirror):
        x0, y0, x1, y1 = bounds
        return (x0, y0, x1, y1) if mirror>0 else (x0, -y1, x1, -y0)

    def stand(label, x, y, floor, mirror):
        bounds = mirror_footprint((x-1.1, y-.8, x+1.1, y+.8), mirror)
        transform = placed(fuel, bounds, floor, 180 if mirror>0 else 0, u.Vector(1,1,1))
        add(label, fuel, transform)

    def park(key, bounds, floor, yaw, scale):
        entry = DATA["assignments"][key]
        mesh = meshes[entry["design"]]
        transform = placed(mesh, bounds, floor+.45, yaw, scale)
        label = key+" / "+entry["squadron"]+" / "+entry["design"]
        aircraft[label] = (mesh, transform, key, entry)
        parking_volumes.append((key, volume(mesh, transform)))

    for bank in DATA["banks"]:
        side = bank["side"]
        code = side[0]
        mirror = -1 if side == "Port" else 1
        assert len(bank["stalls_per_tier"]) == 16
        for tier, floor in ((1, LOWER_Z), (2, UPPER_Z)):
            stalls = bank["stalls_per_tier"] if tier == 1 else bank["upper_stalls"]
            for slot, bounds in enumerate(stalls, 1):
                key = f"D14-{code}-F{tier}-{slot:02}"
                mesh = meshes[DATA["assignments"][key]["design"]]
                # Four live inventory slots are staged in the Deck 13 ready bays.
                if code=='P' and tier==1 and 9<=slot<=12:
                    ready_side=-1 if slot<11 else 1
                    x=570 if slot%2 else 625
                    park(key,(x-25,ready_side*98-15,x+25,ready_side*98+15),-2034.1747139,
                         180 if ready_side>0 else 0,samples[mesh])
                else:
                    park(key, bounds, floor, 180 if mirror>0 else 0, samples[mesh])
            aisles = bank["taxi_aisles"] if tier == 1 else bank["upper_taxi_aisles"]
            for footprint in aisles+[bank["fighter_lift_footprint"]]:
                reserved.append(volume(cube, box_transform(footprint, floor, floor+740)))
            stand(f"{side} tier {tier} aft fuel service", -551, 153, floor, mirror)
            stand(f"{side} tier {tier} forward fuel service", -354, 153, floor, mirror)

        lift = bank["fighter_lift_footprint"]
        # Keep the existing recovery ramp and its lower landing exposed. Use
        # the outboard side to join the two halves of the upper bank.
        slabs = ((-595, 151, -428, 333), (-378, 151, -342, 333),
                 (-428, 278, -378, 333), (-595, 333, -342, 366),
                 (-342, 189, -330, 333), (-330, 223, -317, 333))
        for index, area in enumerate(slabs, 1):
            bounds = mirror_footprint(area, mirror)
            transform = box_transform(bounds, UPPER_Z-SLAB_DEPTH, UPPER_Z)
            assert not overlaps(volume(cube, transform),
                                volume(cube, box_transform(lift, UPPER_Z-SLAB_DEPTH, UPPER_Z)))
            add(f"{side} upper parking slab {index}", cube, transform, steel)

        # Put the outboard and inboard supports inside the slab edge, between
        # berth rows in X. A service corridor is clear between the supports.
        for index, x in enumerate((-594, -560, -516, -472, -430, -376, -343), 1):
            for y in (152*mirror, 332*mirror):
                column = (x-.6, y-.55, x+.6, y+.55)
                transform = box_transform(column, LOWER_Z, UPPER_Z-SLAB_DEPTH)
                add(f"{side} upper parking support {index} {abs(y)}", cube, transform, steel)

    zodiac = meshes["Zodiac"]
    extent = zodiac.get_bounds().box_extent
    zodiac_scale = min(3962/max(extent.x, extent.y), 2390.5/min(extent.x, extent.y))
    for bank in DATA["zodiac_banks"]:
        side = bank["side"]
        mirror = -1 if side == "Port" else 1
        for slot, bounds in enumerate(bank["berths"], 1):
            yaw = 90 if extent.y>extent.x else 0
            park(f"D14-{side[0]}-Z1-{slot:02}", bounds, LOWER_Z, yaw,
                 u.Vector(zodiac_scale, zodiac_scale, zodiac_scale))
        for index, x in enumerate((229, 409, 589), 1):
            stand(f"{side} Zodiac fuel service {index}", x, 144, LOWER_Z, mirror)
        lift = bank["deck_14_lift_candidate"]
        if lift:
            reserved.append(volume(cube, box_transform(lift, LOWER_Z, LOWER_Z+2000)))

    for bank in DATA["ready_reserve_banks"]:
        side = bank["side"]
        for slot, bounds in enumerate(bank["berths"], 1):
            park(f"D14-{side[0]}-R1-{slot:02}", bounds, LOWER_Z,
                 180 if side == "Starboard" else 0, samples[meshes["Thunderbolt"]])

    assert len(parking_volumes) == len(DATA["assignments"]) == 80
    assert all(not overlaps(bounds, other) for _, bounds in parking_volumes for other in reserved)
    upper_floor_volumes = [volume(cube, transform) for label, transform in additions[(cube, steel)]
                           if "upper parking slab" in label]
    recovery_volumes = [volume(a.static_mesh_component.static_mesh, a.get_actor_transform())
                        for a in scene if isinstance(a, u.StaticMeshActor)
                        and a.get_actor_label().endswith(("recovery branch ramp", "recovery lift lower landing"))]
    assert len(recovery_volumes) == 4
    assert all(not overlaps(slab, ramp) for slab in upper_floor_volumes for ramp in recovery_volumes)
    for index, (label, bounds) in enumerate(parking_volumes):
        assert all(not overlaps(bounds, other) for _, other in parking_volumes[index+1:]), label
        assert all(not overlaps(bounds, ramp) for ramp in recovery_volumes), label
        if "-F2-" in label:
            assert bounds[5] < -2034, label
            assert any(slab[0] <= bounds[0] <= bounds[3] <= slab[3]
                       and slab[1] <= bounds[1] <= bounds[4] <= slab[4]
                       for slab in upper_floor_volumes), label
    for (mesh, material), rows in additions.items():
        if material == steel:
            for label, transform in rows:
                assert all(not overlaps(volume(mesh, transform), bounds)
                           for _, bounds in parking_volumes), label
        if mesh == fuel:
            for label, transform in rows:
                assert all(not overlaps(volume(mesh, transform), other)
                           for other in [*reserved, *(bounds for _, bounds in parking_volumes)]), label

    expected = {label: (mesh, transform, material) for (mesh, material), rows in additions.items()
                for label, transform in rows}
    expected.update({label: (mesh, transform, None) for label, (mesh, transform, _, _) in aircraft.items()})
    old_generated = {a.get_actor_label(): a for a in scene if str(a.get_folder_path()) == FOLDER}
    old_parking = [a for a in scene if str(a.get_folder_path()) == old_folder
                   and isinstance(a, u.StaticMeshActor)]
    old_ids = {(a.static_mesh_component.static_mesh, *coords(a.get_actor_transform()))
               for a in [*old_generated.values(), *old_parking]}
    runtime = Counter((g.get_editor_property("mesh"), *coords(t))
                      for g in groups if g.get_editor_property("walk_collision")
                      and not g.get_editor_property("hidden")
                      for t in g.get_editor_property("transforms"))
    if verify_only:
        assert set(old_generated) == set(expected)
        berths = {str(row.get_editor_property("berth_id")): row
                  for row in layout.get_editor_property("aircraft_berths")}
        assert set(berths) == set(DATA["assignments"])
        for label, (mesh, transform, _) in expected.items():
            actor = old_generated[label]
            assert actor.static_mesh_component.static_mesh == mesh, label
            assert coords(actor.get_actor_transform()) == coords(transform), label
            if label in aircraft:
                _, _, key, entry = aircraft[label]
                row = berths[key]
                assert row.get_editor_property("mesh") == mesh
                assert coords(row.get_editor_property("transform")) == coords(transform)
                assert row.get_editor_property("slot") == entry["slot"]-1
                assert str(row.get_editor_property("design")) == entry["design"]
                assert str(row.get_editor_property("squadron")) == entry["squadron"]
                assert runtime[(mesh, *coords(transform))] == 0, label
            else:
                assert runtime[(mesh, *coords(transform))] == 1, label
        assert not any(is_old_zodiac(g.get_editor_property("mesh"), t, zodiac)
                       for g in groups for t in g.get_editor_property("transforms"))
    else:
        for actor in [*old_generated.values(), *old_parking]:
            assert actors.destroy_actor(actor)
        kept = []
        for g in groups:
            mesh = g.get_editor_property("mesh")
            transforms = g.get_editor_property("transforms")
            filtered = [t for t in transforms if (mesh, *coords(t)) not in old_ids
                        and not is_old_zodiac(mesh, t, zodiac)]
            if filtered:
                if len(filtered) != len(transforms):
                    g.set_editor_property("transforms", filtered)
                kept.append(g)
        for (mesh, material), rows in additions.items():
            group = u.OrionLaunchMeshGroup()
            group.set_editor_property("mesh", mesh)
            group.set_editor_property("materials", [material] if material else [])
            group.set_editor_property("transforms", [t for _, t in rows])
            group.set_editor_property("walk_collision", True)
            group.set_editor_property("chase_row", -1)
            kept.append(group)
        berths = []
        for label, (mesh, transform, key, entry) in aircraft.items():
            berth = u.OrionAircraftBerth()
            berth.set_editor_property("berth_id", key)
            berth.set_editor_property("squadron", entry["squadron"])
            berth.set_editor_property("design", entry["design"])
            berth.set_editor_property("slot", entry["slot"]-1)
            berth.set_editor_property("transform", transform)
            berth.set_editor_property("mesh", mesh)
            berths.append(berth)
        for label, (mesh, transform, material) in expected.items():
            actor = actors.spawn_actor_from_class(u.StaticMeshActor, transform.translation,
                u.MathLibrary.quat_rotator(transform.rotation))
            assert actor, label
            actor.set_actor_label(label)
            actor.set_folder_path(u.Name(FOLDER))
            actor.set_actor_scale3d(transform.scale3d)
            actor.static_mesh_component.set_static_mesh(mesh)
            if material:
                actor.static_mesh_component.set_material(0, material)
            actor.static_mesh_component.set_collision_profile_name("BlockAll")
            if label in aircraft:
                actor.set_editor_property("is_editor_only_actor", True)
        layout.set_editor_property("mesh_groups", kept)
        layout.set_editor_property("aircraft_berths", berths)
        assert levels.save_current_level()
        assert assets.save_loaded_asset(layout, False)
    report = {"aircraft": parking_volumes, "upper_z_cm": UPPER_Z,
              "placements": {label: volume(mesh,t) for label,(mesh,t,_) in expected.items()}}
    (ROOT/"Saved/OrionLowerDeckQA/installed_parking.json").write_text(json.dumps(report,indent=2))
    u.log(f"ORION_PARKING {'VERIFIED' if verify_only else 'INSTALLED'} {len(aircraft)} live hangar assignments, "
          f"{len(additions[(fuel,None)])} fuel stands")


def coords(transform):
    return tuple(round(getattr(transform.translation, axis), 2) for axis in "xyz")


install("-VerifyOrionParking" in u.SystemLibrary.get_command_line())
