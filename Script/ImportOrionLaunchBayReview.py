"""Create walkable normal and launch-operations reviews from the Blender component export."""
from collections import defaultdict
import json
import math
import os
from pathlib import Path

import unreal


SOURCE = Path(unreal.Paths.project_saved_dir()) / "Phase6/OrionLaunchBayComponents"
DEST = "/Game/ThirdPerson/OrionLaunchBayMakeover"
MAP = "/Game/ThirdPerson/Maps/OrionLaunchBayMakeoverReview"
LAUNCH_MAP = "/Game/ThirdPerson/Maps/OrionLaunchBayMakeoverActiveReview"
FURNISHINGS_MAP = "/Game/ThirdPerson/Maps/OrionCenterIslandFurnishings"
REVIEW_LIGHT_LUMENS = 5200
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
tools = unreal.AssetToolsHelpers.get_asset_tools()


def asset(path):
    value = assets.load_asset(path)
    if not value:
        raise RuntimeError(f"Missing Orion launch review asset: {path}")
    return value


def import_mesh(name, replace=False, source=SOURCE):
    package = f"{DEST}/SM_{name}"
    if assets.does_asset_exist(package) and not replace:
        return asset(package)
    options = unreal.FbxImportUI()
    options.import_as_skeletal = False
    options.import_materials = False
    options.import_textures = False
    options.automated_import_should_detect_type = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    settings = options.static_mesh_import_data
    settings.auto_generate_collision = False
    settings.generate_lightmap_u_vs = False
    settings.combine_meshes = True
    settings.transform_vertex_to_absolute = True
    task = unreal.AssetImportTask()
    task.filename = str(source / f"{name}.fbx")
    task.destination_path = DEST
    task.destination_name = "SM_" + name
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = replace
    task.options = options
    task.factory = unreal.FbxFactory()
    tools.import_asset_tasks([task])
    mesh = asset(package)
    assert assets.save_loaded_asset(mesh)
    return mesh


def place_mesh(name, mesh, position, size=None, material=None, collision=False):
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, position)
    actor.set_actor_label(name)
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(mesh)
    if size is not None:
        actor.set_actor_scale3d(unreal.Vector(*size))
    if material is not None:
        component.set_material(0, material)
    component.set_collision_profile_name("BlockAll" if collision else "NoCollision")
    actor.set_actor_enable_collision(collision)
    return actor


def set_launch_lighting(controller, state):
    controller.set_editor_property("recovery_active", state)
    controller.set_recovery_active(state)


def rib_material():
    name = "M_OrionLaunchRibSurface"
    path = f"{DEST}/{name}"
    if assets.does_asset_exist(path):
        return asset(path)
    library = unreal.MaterialEditingLibrary
    material = tools.create_asset(name, DEST, unreal.Material, unreal.MaterialFactoryNew())
    texture_root = "/Game/VattalusAssets/Common/Textures/Trimsheet"
    albedo = asset(f"{texture_root}/T_Trimsheet_D_BlackGrey")
    normal = asset(f"{texture_root}/T_Trimsheet_N")
    coords = {}
    for channel in (1, 2):
        coordinate = library.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
        coordinate.set_editor_property("coordinate_index", channel)
        coords[channel] = coordinate

    def sample(parameter, texture, sampler, channel):
        node = library.create_material_expression(material, unreal.MaterialExpressionTextureSampleParameter2D)
        node.set_editor_property("parameter_name", parameter)
        node.set_editor_property("texture", texture)
        node.set_editor_property("sampler_type", sampler)
        assert library.connect_material_expressions(coords[channel], "", node, "UVs")
        return node

    color_type = (unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if albedo.get_editor_property("srgb")
                  else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    tiled = sample("TiledSteelColor", albedo, color_type, 1)
    detail = sample("RibDetailColor", albedo, color_type, 2)
    normal_type = unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL
    tiled_normal = sample("TiledSteelNormal", normal, normal_type, 1)
    detail_normal = sample("RibDetailNormal", normal, normal_type, 2)
    enabled = library.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
    enabled.set_editor_property("parameter_name", "UseRibDetail")
    enabled.set_editor_property("default_value", 0)
    for base, overlay, target in ((tiled, detail, unreal.MaterialProperty.MP_BASE_COLOR),
                                  (tiled_normal, detail_normal, unreal.MaterialProperty.MP_NORMAL)):
        blend = library.create_material_expression(material, unreal.MaterialExpressionLinearInterpolate)
        for node, output, pin in ((base, "RGB", "A"), (overlay, "RGB", "B"), (enabled, "", "Alpha")):
            assert library.connect_material_expressions(node, output, blend, pin)
        assert library.connect_material_property(blend, "", target)
    for parameter, value, target in (("SteelMetallic", .62, unreal.MaterialProperty.MP_METALLIC),
                                     ("SteelRoughness", .48, unreal.MaterialProperty.MP_ROUGHNESS)):
        constant = library.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
        constant.set_editor_property("parameter_name", parameter)
        constant.set_editor_property("default_value", value)
        assert library.connect_material_property(constant, "", target)
    library.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material


def rib_instance(name, material):
    path = f"{DEST}/MI_{name}"
    instance = (asset(path) if assets.does_asset_exist(path)
                else tools.create_asset("MI_" + name, DEST, unreal.MaterialInstanceConstant,
                                        unreal.MaterialInstanceConstantFactoryNew()))
    unreal.MaterialEditingLibrary.set_material_instance_parent(instance, material)
    assert assets.save_loaded_asset(instance)
    return instance


def fit_bulkhead_part(label, mesh, center, dimensions, yaw, material=None, mirror=False):
    bounds = mesh.get_bounds()
    sizes = bounds.box_extent * 2
    scale = unreal.Vector(*(100 * size / max(extent, 1)
                            for size, extent in zip(dimensions, (sizes.x, sizes.y, sizes.z))))
    if mirror:
        scale.x *= -1
    pivot = bounds.origin
    offset = unreal.Vector(pivot.x * scale.x, pivot.y * scale.y, pivot.z * scale.z)
    angle = math.radians(yaw)
    cos_yaw, sin_yaw = math.cos(angle), math.sin(angle)
    offset = unreal.Vector(offset.x*cos_yaw - offset.y*sin_yaw,
                           offset.x*sin_yaw + offset.y*cos_yaw, offset.z)
    part = place_mesh(label, mesh, center - offset, (scale.x, scale.y, scale.z), material)
    part.set_actor_rotation(unreal.Rotator(yaw=yaw), True)
    return part


def place_terminal_workstation(label, position, y, floor, yaw):
    pack = "/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/CaptainsQuarters/"
    for name, mesh, x, lateral, bottom, width, depth, height, angle in (
            ("desk", "OfficeDesk01_", 713.26, 0.0, 0.0, 1.75, .67, .86, yaw + 90),
            ("keyboard", "Keyboard01_", 713.12, 0.0, .86, .49, .22, .045, yaw + 90),
            ("chair", "OfficeChair01_001", 712.24, .92, 0.0, .63, .65, .94, yaw + 90)):
        part = fit_bulkhead_part(f"{label} integrated {name}", asset(pack + "Fenris_CaptainsQuarters_Prop_" + mesh),
            position(x, y + lateral, floor + 18 + bottom + height / 2), (width, depth, height), angle)
        if name != "keyboard":
            enable_interior_collision(part)


def launch_tube_centerlines():
    path = Path(unreal.Paths.project_content_dir()) / "GameData/Ships/ships.json"
    catalog = json.loads(path.read_text(encoding="utf-8-sig"))
    orion = next(ship for ship in catalog if ship["ShipName"] == "Orion")
    port, starboard = sorted(deck["StartPoint"]["X"] for deck in orion["FlightDeck"] if deck["bLaunchDeck"])
    return port, starboard


def fit_spaceport_transfer_door(label, position, opening, center_y, floor, width, height, yaw):
    pack = "/Game/AsteroidSpaceport/Meshes/Stations/SM_Spaceport_Door_"
    meshes = [asset(pack + name) for name in ("Top", "Bot")]
    bounds = [mesh.get_bounds() for mesh in meshes]
    low = min(box.origin.z - box.box_extent.z for box in bounds)
    high = max(box.origin.z + box.box_extent.z for box in bounds)
    scale_z = height / (high - low)
    # The pack halves share a pivot and a mating seam. Preserve both when fitting.
    result = []
    for index, (mesh, box) in enumerate(zip(meshes, bounds), 1):
        center_z = floor + (box.origin.z - low) * scale_z
        result.append(fit_bulkhead_part(f"{label} recovery style transfer door {index}", mesh,
            position(opening, center_y, center_z),
            (width + .12, 1.73, 2 * box.box_extent.z * scale_z), yaw))
    return result


def launch_floor_material(along_x, forward_sign, ready_room=False):
    name = "M_OrionReadyRoomSteelPanels" if ready_room else "M_OrionLaunchDeckSteelPanels"
    path = f"{DEST}/{name}"
    edit = unreal.MaterialEditingLibrary
    if assets.does_asset_exist(path):
        material = asset(path)
        darken_launch_floor(material, edit, ready_room)
        return material
    material = tools.create_asset(name, DEST, unreal.Material, unreal.MaterialFactoryNew())
    assert material
    position_type = (unreal.MaterialExpressionWorldPosition if ready_room
                     else unreal.MaterialExpressionPreSkinnedPosition)
    local = edit.create_material_expression(material, position_type)
    coords = edit.create_material_expression(material, unreal.MaterialExpressionCustom)
    coords.set_editor_property("description", "4 m launch deck panels")
    coords.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    position_input = unreal.CustomInput()
    position_input.set_editor_property("input_name", "DeckPosition")
    coords.set_editor_property("inputs", [position_input])
    longitudinal, transverse = ("x", "y") if along_x else ("y", "x")
    coords.set_editor_property("code",
        f"return float2(DeckPosition.{longitudinal} * {forward_sign}.0, DeckPosition.{transverse}) / 400.0;")
    vertex_uv = edit.create_material_expression(material, unreal.MaterialExpressionVertexInterpolator)
    assert edit.connect_material_expressions(local, "XYZ" if ready_room else "", coords, "DeckPosition")
    assert edit.connect_material_expressions(coords, "", vertex_uv, "")
    folder = "/Game/ScifiInteriorBundle/ScifiInteriorPack/Textures/T_Floor_B_"
    for channel, kind, pin, output in (
        ("BaseColor", "COLOR", unreal.MaterialProperty.MP_BASE_COLOR, "RGB"),
        ("Normal", "NORMAL", unreal.MaterialProperty.MP_NORMAL, "RGB"),
        ("Roughness", "LINEAR_COLOR", unreal.MaterialProperty.MP_ROUGHNESS, "R"),
    ):
        texture = asset(folder + channel)
        sample = edit.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        sample.set_editor_property("texture", texture)
        sample.set_editor_property("sampler_type", getattr(unreal.MaterialSamplerType, "SAMPLERTYPE_" + kind))
        assert edit.connect_material_expressions(vertex_uv, "", sample, "UVs")
        assert edit.connect_material_property(sample, output, pin)
    metallic = edit.create_material_expression(material, unreal.MaterialExpressionConstant)
    metallic.set_editor_property("r", .65)
    assert edit.connect_material_property(metallic, "", unreal.MaterialProperty.MP_METALLIC)
    darken_launch_floor(material, edit, ready_room)
    return material


def darken_launch_floor(material, edit, ready_room):
    color = unreal.MaterialProperty.MP_BASE_COLOR
    source = edit.get_material_property_input_node(material, color)
    tint = source if isinstance(source, unreal.MaterialExpressionMultiply) else None
    factor = .28 if ready_room else .0075
    metallic = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_METALLIC)
    metalness = .65 if ready_room else .93
    roughness_pin = unreal.MaterialProperty.MP_ROUGHNESS
    roughness = edit.get_material_property_input_node(material, roughness_pin)
    roughness_sample = (next(node for node in edit.get_inputs_for_material_expression(material, roughness)
                             if isinstance(node, unreal.MaterialExpressionTextureSample))
                        if isinstance(roughness, unreal.MaterialExpressionMax) else roughness)
    linear_color = unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
    needs_sampler_fix = roughness_sample.get_editor_property("sampler_type") != linear_color
    if needs_sampler_fix:
        roughness_sample.set_editor_property("sampler_type", linear_color)
    if (not needs_sampler_fix and tint and abs(tint.get_editor_property("const_b") - factor) < .001
            and abs(metallic.get_editor_property("r") - metalness) < .001):
        return
    if not tint:
        tint = edit.create_material_expression(material, unreal.MaterialExpressionMultiply)
        assert edit.connect_material_expressions(source, "RGB", tint, "A")
        assert edit.connect_material_property(tint, "", color)
    tint.set_editor_property("const_b", factor)
    metallic.set_editor_property("r", metalness)
    if not ready_room:
        minimum = roughness
        if not isinstance(minimum, unreal.MaterialExpressionMax):
            minimum = edit.create_material_expression(material, unreal.MaterialExpressionMax)
            assert edit.connect_material_expressions(roughness_sample, "R", minimum, "A")
            assert edit.connect_material_property(minimum, "", roughness_pin)
        minimum.set_editor_property("const_b", .76)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material)
    unreal.log(f"ORION_LAUNCH_DECK_STEEL_TONE base {factor}, metalness {metalness}")


def launch_panel_steel():
    name = "M_OrionLaunchInstancedSteel"
    path = f"{DEST}/{name}"
    if assets.does_asset_exist(path):
        material = asset(path)
        usage = "used_with_instanced_static_meshes"
        edit = unreal.MaterialEditingLibrary
        material.set_editor_property(usage, True)
        for value, pin in ((.055, unreal.MaterialProperty.MP_BASE_COLOR),
                           (.45, unreal.MaterialProperty.MP_METALLIC)):
            edit.get_material_property_input_node(material, pin).set_editor_property("r", value)
        edit.recompile_material(material)
        assert assets.save_loaded_asset(material)
        return material
    material = tools.create_asset(name, DEST, unreal.Material, unreal.MaterialFactoryNew())
    assert material
    material.set_editor_property("used_with_instanced_static_meshes", True)
    edit = unreal.MaterialEditingLibrary
    for value, pin in ((.055, unreal.MaterialProperty.MP_BASE_COLOR),
                       (.45, unreal.MaterialProperty.MP_METALLIC),
                       (.78, unreal.MaterialProperty.MP_ROUGHNESS)):
        node = edit.create_material_expression(material, unreal.MaterialExpressionConstant)
        node.set_editor_property("r", value)
        assert edit.connect_material_property(node, "", pin)
    scratches = edit.create_material_expression(material, unreal.MaterialExpressionTextureSample)
    scratches.set_editor_property("texture", asset(
        "/Game/ScifiInteriorBundle/SciFiInterior2/Textures/T_ScratchedMetal_Normal"))
    scratches.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    normal = edit.create_material_expression(material, unreal.MaterialExpressionLinearInterpolate)
    flat = edit.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
    flat.set_editor_property("constant", unreal.LinearColor(0, 0, 1, 1))
    normal.set_editor_property("const_alpha", .22)
    assert edit.connect_material_expressions(flat, "", normal, "A")
    assert edit.connect_material_expressions(scratches, "RGB", normal, "B")
    assert edit.connect_material_property(normal, "", unreal.MaterialProperty.MP_NORMAL)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material


def install_launch_floor_panels(position, floor, along_x):
    name = "Orion launch floor panels (instanced)"
    source, = (actor for actor in actors.get_all_level_actors() if actor.get_actor_label() == "OrionLaunchDeck")
    source.set_actor_hidden_in_game(True)  # The original deck still supplies the collision.
    for actor in actors.get_all_level_actors():
        if actor.get_actor_label() in (name, "OrionLaunchDeckGrating"):
            assert actors.destroy_actor(actor)
    platform = actors.spawn_actor_from_class(unreal.OrionLaunchFloorPanels, unreal.Vector())
    platform.set_actor_label(name)
    instances = platform.get_editor_property("panels")
    source_panel = "/Game/OrionMarsOperations/Meshes/Floors_Ceilings/SM_FlatFloorSquare"
    panel_path = DEST + "/SM_OrionLaunchPanel"
    mesh = (asset(panel_path) if assets.does_asset_exist(panel_path)
            else assets.duplicate_asset(source_panel, panel_path))
    assert mesh
    steel = launch_panel_steel()
    source.get_component_by_class(unreal.StaticMeshComponent).set_material(0, steel)
    for slot in range(len(mesh.get_editor_property("static_materials"))):
        mesh.set_material(slot, steel)
    nanite = mesh.get_editor_property("nanite_settings")
    if nanite.get_editor_property("enabled"):
        nanite.set_editor_property("enabled", False)
        mesh.set_editor_property("nanite_settings", nanite)
    assert assets.save_loaded_asset(mesh)
    instances.set_static_mesh(mesh)
    instances.set_editor_property("disallow_nanite", True)
    bounds = mesh.get_bounds()
    run_min, run_max, lane_inner, lane_outer = 715.5, 932.7, 17.7, 85
    rows = round((run_max-run_min)/2)
    columns = round((lane_outer-lane_inner)/2)
    dx, dy = (run_max-run_min)/rows, (lane_outer-lane_inner)/columns
    width, depth = (dx, dy) if along_x else (dy, dx)
    scale = unreal.Vector(width*50/bounds.box_extent.x, depth*50/bounds.box_extent.y, 1)
    offset = unreal.Vector(bounds.origin.x*scale.x, bounds.origin.y*scale.y,
                           bounds.origin.z+bounds.box_extent.z)
    transforms = []
    for sign in (-1, 1):
        for i in range(rows):
            for j in range(columns):
                transform = unreal.Transform()
                transform.set_editor_property("translation",
                    position(run_min+(i+.5)*dx, sign*(lane_inner+(j+.5)*dy), floor+.002)-offset)
                transform.set_editor_property("scale3d", scale)
                transforms.append(transform)
    instances.add_instances(transforms, False)
    assert instances.get_instance_count() == 2*rows*columns
    unreal.log(f"ORION_LAUNCH_FLOOR_PANELS {len(transforms)} instances sharing one static mesh")


def install_recovery_ceiling(along_x, dimensions, position):
    prefix = "Recovery-style launch ceiling / "
    scene = actors.get_all_level_actors()
    kit = "/Game/ScifiInteriorBundle/SciFiInterior2/Meshes/"
    lamp = asset(kit + "SM_Ceiling_Lamp_B")
    cube = asset("/Engine/BasicShapes/Cube")
    metal = asset("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothDarkMetal")
    for actor in scene:
        label = actor.get_actor_label()
        if label.startswith(prefix):
            assert actors.destroy_actor(actor)
        elif "CeilingFixture" in label:
            actor.set_actor_hidden_in_game(True)
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        for y in (20, 74):
            place_mesh(prefix + side + " mounting rail", cube, position(825, sign*y, 20.28),
                       dimensions((220, 1.8, .24)), metal)
            for x in range(720, 931, 15):
                fit_bulkhead_part(prefix + side + " hanging fixture", lamp, position(x, sign*y, 20.02),
                                  (1.75, 5.55, .57), 90 if along_x else 0)
    unreal.log("ORION_LAUNCH_RECOVERY_CEILING installed")


def fit_fenris_personnel_leaf(door):
    leaf = asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/"
                 "Fenris_Brig_Door150cm_01_")
    visible = door.get_editor_property("leaf_mesh")
    visible.set_static_mesh(leaf)
    extent, pivot = leaf.get_bounds().box_extent, leaf.get_bounds().origin
    scale = unreal.Vector(87/max(extent.x, 1), 10/max(extent.y, 1), 105/max(extent.z, 1))
    visible.set_relative_scale3d(scale)
    visible.set_relative_location(unreal.Vector(-pivot.x*scale.x, -pivot.y*scale.y, -pivot.z*scale.z),
                                  False, True)
    assert visible.get_editor_property("static_mesh") == leaf


def finish_center_island(along_x, dimensions, position, floor, metal):
    prefix = "Launch center island / "
    scene = actors.get_all_level_actors()
    legacy, = (actor for actor in scene if actor.get_actor_label() == "OrionLaunchCenterSpine")
    legacy.set_actor_hidden_in_game(False)
    enable_interior_collision(legacy)
    controller, = (actor for actor in scene if isinstance(actor, unreal.RecoveryBayLighting))
    fixtures = [actor for actor in controller.get_editor_property("fixture_lenses")
                if actor and not actor.get_actor_label().startswith(prefix)]
    strips = []
    for actor in scene:
        if actor.get_actor_label().startswith(prefix):
            assert actors.destroy_actor(actor)
    cube = asset("/Engine/BasicShapes/Cube")
    glass = asset("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass")
    lens = asset("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens")
    source = Path(unreal.Paths.project_dir()) / "ArtSource/Assets/Orion/LaunchBay"
    light_bar = import_mesh("OrionIslandWindowLightBar", source=source)
    cabinet = import_mesh("OrionIslandMachineryCabinet", source=source)
    window_shell = import_mesh("OrionIslandWindowShell", source=source)
    configure_interior_collision(window_shell)
    shell_steel = asset("/Game/ScifiInteriorBundle/SciFiInterior2/Materials/MI_Metal_A")
    legacy.get_component_by_class(unreal.StaticMeshComponent).set_material(0, shell_steel)
    slots = light_bar.get_editor_property("static_materials")
    assert len(slots) == 2 and "Diffuser" in str(slots[0].get_editor_property("imported_material_slot_name")), slots
    machinery_trim = metal
    start, end, half_width = 726.0, 914.0, 13.074
    run, x = end-start, (start+end)/2
    room_floor, room_height = floor+4.60, 4.5
    island = legacy
    fenris = "/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/"
    corridor = fenris + "Corridor/Fenris_Corridor_"
    kit_yaw = 90 if along_x else 0
    deck_start, deck_z = start, room_floor
    entry_x, entry_y = 724.5, 14.15
    shop_start = entry_x+1.5
    well_start, well_end, well_half_width = 728.0, 732.0, 1.7

    def surface_sections(start_x, lateral_edge, cutouts):
        first = start_x
        for left, right, lo, hi in cutouts:
            yield first, left, -lateral_edge, lateral_edge, 3
            yield left, right, -lateral_edge, lo, 1
            yield left, right, hi, lateral_edge, 1
            first = right
        yield first, end, -lateral_edge, lateral_edge, 3


    def tiles(label, mesh, first, last, height, y0, y1, columns, ceiling=False):
        thickness = mesh.get_bounds().box_extent.z / 50
        rows = max(1, round((last-first) / 3))
        tile_run, tile_width = (last-first) / rows, (y1-y0) / columns
        z = height + thickness/2 if ceiling else height + .003 - thickness/2
        for row in range(rows):
            for column in range(columns):
                center = position(first + (row+.5)*tile_run, y0+(column+.5)*tile_width, z)
                fit_bulkhead_part(prefix + label, mesh, center, (tile_width, tile_run, thickness), kit_yaw)

    floor_tile = asset(corridor + "C_Floor_B_450x300cm_002")
    ceiling_tile = asset(corridor + "C_Ceiling_B_450x300cm_003")
    deck_sections = surface_sections(deck_start, half_width, (
        (well_start, well_end, -well_half_width, well_half_width),
    ))
    for first, last, y0, y1, columns in deck_sections:
        support = place_mesh(prefix + " machinery room floor collision", cube,
                             position((first+last)/2, (y0+y1)/2, deck_z-.15),
                             dimensions((last-first, y1-y0, .30)), metal, collision=True)
        support.set_actor_hidden_in_game(True)
        tiles("Fenris interior floor tile", floor_tile, first, last, deck_z, y0, y1, columns)
    roof_edge = half_width-room_height
    tiles("Fenris interior ceiling tile", ceiling_tile, start, end,
          room_floor+room_height, -roof_edge, roof_edge, 1, True)

    ceiling_light = asset(corridor + "C_Ceiling_B_450x300cm_02_Lights_002")
    stations = [start + 1.1, *range(724, 913, 8)]
    for station in stations:
        fit_bulkhead_part(prefix + " Fenris ceiling fixture", ceiling_light,
                          position(station, 0, room_floor+room_height-.09),
                          (3.2, 2.6, .12), kit_yaw)
        light = actors.spawn_actor_from_class(unreal.PointLight,
                    position(station, 0, room_floor+room_height-.28))
        light.set_actor_label(prefix + " steady interior aisle light")
        component = light.get_component_by_class(unreal.PointLightComponent)
        component.set_mobility(unreal.ComponentMobility.MOVABLE)
        component.set_intensity(650)
        component.set_attenuation_radius(750)
        component.set_light_color(unreal.LinearColor(1, .94, .86, 1))
        component.set_cast_shadows(False)
    unreal.log(f"ORION_ISLAND_INTERIOR_LIGHTING {len(stations)} steady Fenris ceiling fixtures")

    doorway = asset(corridor + "C_Wall_A_300cm_Doorway01_")
    wall_tile = asset(corridor + "C_Wall_A_350cm_003")
    for end_x, label in ((start+.12, "bulkhead end"), (end-.12, "bow end")):
        for index in range(9):
            height = (index+.5)*.50
            width = 2*(half_width-height)
            place_mesh(prefix + " viewing room " + label + " closure", cube,
                       position(end_x, 0, room_floor+height),
                       dimensions((.24, width, .515)), shell_steel, collision=True)

    for sign, side in ((-1, "Port"), (1, "Starboard")):
        entry_yaw = (0 if along_x else 90) + (180 if sign < 0 else 0)
        fit_bulkhead_part(prefix + side + " flight deck Fenris entry frame", doorway,
                          position(entry_x, sign*entry_y, floor+1.23), (2.42, .42, 2.46), entry_yaw)
        door = actors.spawn_actor_from_class(unreal.PersonnelSlidingDoor,
                   position(entry_x, sign*entry_y, floor+1.05), unreal.Rotator(yaw=entry_yaw))
        door.set_actor_label(prefix + side + " flight deck automatic Fenris entry")
        fit_fenris_personnel_leaf(door)
        for edge in (-1, 1):
            place_mesh(prefix + side + " flight deck door jamb return", cube,
                       position(entry_x + edge*1.11, sign*15.1, floor+1.24),
                       dimensions((.46, 4.2, 2.48)), shell_steel, collision=True)
        place_mesh(prefix + side + " flight deck door header return", cube,
                   position(entry_x, sign*15.1, floor+2.49),
                   dimensions((2.62, 4.2, .22)), shell_steel, collision=True)
        place_mesh(prefix + side + " flight deck flush door sill", cube,
                   position(entry_x, sign*15.1, floor-.10),
                   dimensions((2.62, 4.2, .20)), shell_steel, collision=True)
    passage_front, passage_back = entry_x-1.65, shop_start
    passage_floor = place_mesh(prefix + " Fenris through-passage floor collision", cube,
                               position((passage_front+passage_back)/2, 0, floor-.17),
                               dimensions((passage_back-passage_front, 35, .34)), metal, collision=True)
    passage_floor.set_actor_hidden_in_game(True)
    tiles("Fenris passage floor tile", floor_tile, passage_front, passage_back,
          floor, -17.5, 17.5, 10)
    tiles("Fenris passage ceiling tile", ceiling_tile, passage_front, passage_back,
          floor+2.62, -17.5, 17.5, 10, True)
    side_sections = ((passage_front, -16.4, 16.4),
                     (passage_back, -16.4, -6.35), (passage_back, 6.35, 16.4))
    for at_x, first, last in side_sections:
        count = max(1, round((last-first)/3))
        width = (last-first)/count
        for index in range(count):
            center = position(at_x, first+(index+.5)*width, floor+1.31)
            wall = place_mesh(prefix + " through-passage wall collision", cube, center,
                               dimensions((.16, width, 2.62)), metal, collision=True)
            wall.set_actor_hidden_in_game(True)
            fit_bulkhead_part(prefix + " Fenris passage wall tile", wall_tile,
                              center, (width, .18, 2.62), kit_yaw)
    for y in (-15.2, -9, -2.5, 2.5, 9, 15.2):
        fit_bulkhead_part(prefix + " Fenris passage ceiling fixture", ceiling_light,
                          position(entry_x, y, floor+2.48), (2.6, 2.6, .12), kit_yaw)
        light = actors.spawn_actor_from_class(unreal.PointLight, position(entry_x, y, floor+2.28))
        light.set_actor_label(prefix + " passage light")
        lamp = light.get_component_by_class(unreal.PointLightComponent)
        lamp.set_mobility(unreal.ComponentMobility.MOVABLE)
        lamp.set_intensity(390)
        lamp.set_attenuation_radius(550)
        lamp.set_cast_shadows(False)
    shop_edge, shop_height = 6.35, 4.25
    shop_width, shop_run = 2*shop_edge, end-shop_start
    shop_floor_sections = surface_sections(shop_start, shop_edge, (
        (well_start, well_end, -well_half_width, well_half_width),
    ))
    for first, last, y0, y1, columns in shop_floor_sections:
        support = place_mesh(prefix + " machinery shop floor collision", cube,
                             position((first+last)/2, (y0+y1)/2, floor-.16),
                             dimensions((last-first, y1-y0, .32)), metal, collision=True)
        support.set_actor_hidden_in_game(True)
        tiles("Fenris machinery shop floor tile", floor_tile, first, last, floor, y0, y1, columns)
    ceiling_sections = surface_sections(shop_start, shop_edge, (
        (well_start, well_end, -well_half_width, well_half_width),
    ))
    for first, last, y0, y1, columns in ceiling_sections:
        tiles("Fenris machinery shop ceiling tile", ceiling_tile, first, last,
              floor+shop_height, y0, y1, columns, True)
    wall_sections = round(shop_run / 3.5)
    panel_width = shop_run / wall_sections
    wall_yaw = 0 if along_x else 90
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        box_start = shop_start
        fit_bulkhead_part(prefix + side + " machinery shop end wall", wall_tile,
                          position(end-.12, sign*shop_edge/2, floor+shop_height/2),
                          (shop_edge, .24, shop_height), kit_yaw)
        for index in range(wall_sections):
            wx = box_start + (index+.5)*panel_width
            fit_bulkhead_part(prefix + side + " Fenris shop wall panel", wall_tile,
                              position(wx, sign*shop_edge, floor+shop_height/2),
                              (panel_width+.008, .24, shop_height), wall_yaw)
        place_mesh(prefix + side + " shop wall collider", cube,
                   position((shop_start+end)/2, sign*shop_edge, floor+shop_height/2),
                   dimensions((shop_run, .20, shop_height)), metal, collision=True).set_actor_hidden_in_game(True)
    place_mesh(prefix + " shop rear wall collider", cube, position(end-.13, 0, floor+shop_height/2),
               dimensions((.24, shop_width, shop_height)), metal, collision=True).set_actor_hidden_in_game(True)
    for station in range(738, 913, 8):
        fit_bulkhead_part(prefix + " Fenris shop overhead fixture", ceiling_light,
                          position(station, 0, floor+shop_height-.10), (3.2, 2.6, .12), kit_yaw)
        light = actors.spawn_actor_from_class(unreal.PointLight, position(station, 0, floor+shop_height-.24))
        light.set_actor_label(prefix + " steady machinery shop light")
        lamp = light.get_component_by_class(unreal.PointLightComponent)
        lamp.set_mobility(unreal.ComponentMobility.MOVABLE)
        lamp.set_intensity(620)
        lamp.set_attenuation_radius(740)
        lamp.set_cast_shadows(False)
    operations = "/Game/OrionMarsOperations/Meshes/"
    hose_kits = [asset(operations + "Floors_Ceilings/SM_CeilingHoses_" + kind)
                 for kind in ("A", "B")]
    equipment = (
        (asset(operations + "IndustrProps/SM_CargoRack"), (3.2, 1.65, 2.75)),
        (asset(operations + "IndustrProps/SM_WaterTank"), (2.5, 1.90, 2.70)),
        (asset(operations + "Furniture/SM_Crate_1"), (1.9, 1.75, 1.65)),
    )
    hose_count, prop_count = 0, 0
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        for index, x_pos in enumerate(range(744, 908, 8)):
            hose = hose_kits[(index + (sign > 0)) % len(hose_kits)]
            size = hose.get_bounds().box_extent
            along_mesh_x = size.x >= size.y
            yaw = 0 if along_x == along_mesh_x else 90
            hose_size = (8.0, 1.20, .50) if along_mesh_x else (1.20, 8.0, .50)
            fit_bulkhead_part(prefix + side + " ceiling hose run", hose,
                              position(x_pos, sign*4.35, floor+shop_height-.20),
                              hose_size, yaw)
            hose_count += 1
        for index, x_pos in enumerate((750, 779, 807, 837, 867, 896, 906)):
            prop, (length, depth, height) = equipment[(index + (sign > 0)) % len(equipment)]
            center = position(x_pos, sign*4.9, floor+height/2)
            fit_bulkhead_part(prefix + side + " shop " + prop.get_name(), prop, center,
                              (depth, length, height), kit_yaw)
            collision = place_mesh(prefix + side + " shop equipment collision", cube, center,
                                   dimensions((length, depth, height)), collision=True)
            collision.set_actor_hidden_in_game(True)
            prop_count += 1
    unreal.log(f"ORION_SHOP_EQUIPMENT {prop_count} imported props and {hose_count} overhead hose sections")

    for side, y in (("Port", -well_half_width), ("Starboard", well_half_width)):
        place_mesh(prefix + side + " upper elevator well guard", cube,
                   position((well_start+well_end)/2, y, deck_z+.55),
                   dimensions((well_end-well_start, .10, 1.10)), metal, collision=True)
    place_mesh(prefix + " upper elevator rear well guard", cube,
               position(well_start, 0, deck_z+.55),
               dimensions((.10, 2*well_half_width, 1.10)), metal, collision=True)
    lift = actors.spawn_actor_from_class(
        unreal.OrionIslandElevator, position((well_start+well_end)/2, 0, floor-.10),
        unreal.Rotator(yaw=0 if along_x else 90))
    lift.set_actor_label(prefix + " powered viewing room elevator")
    travel = (deck_z-floor)*100
    lift.set_editor_property("travel_centimeters", travel)
    platform = lift.get_editor_property("platform")
    platform.set_static_mesh(cube)
    platform.set_material(0, metal)
    platform.set_relative_scale3d(unreal.Vector(well_end-well_start-.12, 2*well_half_width-.12, .20))
    for name, height in (("lower_gate", 65), ("upper_gate", travel+65)):
        gate = lift.get_editor_property(name)
        gate.set_static_mesh(cube)
        gate.set_material(0, metal)
        gate.set_relative_scale3d(unreal.Vector(.10, 2*well_half_width, 1.10))
        gate.set_relative_location(unreal.Vector((well_end-well_start)*50, 0, height), False, True)
    for side, sign in (("port", -1), ("starboard", 1)):
        leaf = lift.get_editor_property("cabin_door_" + side)
        leaf.set_static_mesh(cube)
        leaf.set_material(0, glass)
        leaf.set_relative_scale3d(unreal.Vector(.065, .80, 2.60))
        leaf.set_relative_location(unreal.Vector(184, sign*123, 140), False, True)
    # Leave the landing-facing edge open and carry the cabin with the platform.
    lift_x = (well_start+well_end)/2
    lift_run = well_end-well_start-.12
    cabin_width = 2*well_half_width-.12
    cabin_height = 2.65
    cabin = []
    for side, sign in (("Port", -1), ("Starboard", 1)):
        cabin.append(place_mesh(prefix + side + " cabin door sidelight", cube,
                     position(lift_x+1.92, sign*1.23, floor+1.30),
                     dimensions((.06, .82, 2.60)), glass, collision=True))
    floor_thickness = floor_tile.get_bounds().box_extent.z / 50
    cabin.append(fit_bulkhead_part(prefix + " Fenris elevator tread plate", floor_tile,
                 position(lift_x, 0, floor+.004-floor_thickness/2),
                 (cabin_width, lift_run, floor_thickness), kit_yaw))
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        y = sign*(cabin_width/2-.055)
        cabin.append(place_mesh(prefix + side + " lift glass enclosure", cube,
                     position(lift_x, y, floor+cabin_height/2),
                     dimensions((lift_run, .07, cabin_height)), glass, collision=True))
        cabin.append(place_mesh(prefix + side + " lift handrail", cube,
                     position(lift_x, y-sign*.13, floor+.96),
                     dimensions((lift_run-.52, .075, .075)), shell_steel))
        for x in (lift_x-lift_run/2+.065, lift_x+lift_run/2-.065):
            cabin.append(place_mesh(prefix + side + " lift glass corner post", cube,
                         position(x, y, floor+cabin_height/2),
                         dimensions((.13, .11, cabin_height)), shell_steel))
        for z in (.07, cabin_height-.07):
            cabin.append(place_mesh(prefix + side + " lift glass trim rail", cube,
                         position(lift_x, y, floor+z),
                         dimensions((lift_run, .11, .14)), shell_steel))
    cabin.append(place_mesh(prefix + " lift rear glass panel", cube,
                 position(lift_x-lift_run/2+.055, 0, floor+cabin_height/2),
                 dimensions((.07, cabin_width, cabin_height)), glass, collision=True))
    for z in (.07, cabin_height-.07):
        cabin.append(place_mesh(prefix + " lift rear glass trim rail", cube,
                     position(lift_x-lift_run/2+.055, 0, floor+z),
                     dimensions((.11, cabin_width, .14)), shell_steel))
    cabin.append(place_mesh(prefix + " lift rear handrail", cube,
                 position(lift_x-lift_run/2+.19, 0, floor+.96),
                 dimensions((.075, cabin_width-.42, .075)), shell_steel))
    cabin.append(place_mesh(prefix + " lift cabin roof", cube,
                 position(lift_x, 0, floor+cabin_height+.045),
                 dimensions((lift_run, cabin_width, .09)), metal))
    cabin.append(fit_bulkhead_part(prefix + " Fenris lift ceiling fixture", ceiling_light,
                 position(lift_x, 0, floor+cabin_height-.055), (1.10, 1.50, .10), kit_yaw, metal))
    cabin_light = actors.spawn_actor_from_class(unreal.PointLight, position(lift_x, 0, floor+cabin_height-.20))
    cabin_light.set_actor_label(prefix + " soft lift cabin light")
    lamp = cabin_light.get_component_by_class(unreal.PointLightComponent)
    lamp.set_mobility(unreal.ComponentMobility.MOVABLE)
    lamp.set_intensity(165)
    lamp.set_attenuation_radius(365)
    lamp.set_light_color(unreal.LinearColor(1, .94, .86, 1))
    lamp.set_cast_shadows(False)
    cabin.append(cabin_light)
    keep = unreal.AttachmentRule.KEEP_WORLD
    for part in cabin:
        if isinstance(part, unreal.StaticMeshActor):
            part.get_component_by_class(unreal.StaticMeshComponent).set_mobility(unreal.ComponentMobility.MOVABLE)
        part.attach_to_component(platform, "", keep, keep, keep, False)
        assert part.get_attach_parent_actor() == lift
    unreal.log("ORION_ISLAND_CABIN glass-enclosed lift with Fenris floor and attached handrails")
    unreal.log("ORION_ISLAND_FLIGHT_DECK_ACCESS stacked shop and viewing room with a powered elevator")
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        def slope(label, x_pos, z, length, depth, height, surface, collision, mesh=cube, inset=0):
            # Use the original 1:1 flank slope for the entire window assembly.
            edge = sign * (half_width - z - inset)
            size = mesh.get_bounds().box_extent * 2
            scale = tuple(100 * target / max(extent, 1) for target, extent in
                          zip((length, depth, height*math.sqrt(2)), (size.x, size.y, size.z)))
            part = place_mesh(prefix + side + " " + label, mesh, position(x_pos, edge, room_floor+z),
                              scale, surface, collision=collision)
            longitudinal = unreal.Vector(1,0,0) if along_x else unreal.Vector(0,1,0)
            up = unreal.Vector(0,-sign,1) if along_x else unreal.Vector(-sign,0,1)
            part.set_actor_rotation(unreal.MathLibrary.make_rot_from_xz(longitudinal, up), True)
        # Continue the angled hull past both ends of the window run. These
        # steel returns close the exposed transitions to the original island.
        for label, lo, hi in (("bulkhead", 715.5, start), ("bow", end, 932.73)):
            slope(label + " solid window-band return", (lo+hi)/2, 2.25,
                  hi-lo+.08, .34, 4.54, shell_steel, True)
        sections = 20
        span = run / sections
        for index in range(sections):
            window_x = start + (index+.5)*span
            slope("window aperture shell", window_x, 2.25, span+.012, .32, 4.5,
                  shell_steel, True, window_shell)
            slope("inset machinery room glass", window_x, 2.25, span*(8.98/9.925)+.06, .075, 3.36,
                  glass, True, inset=.12)
            if index % 2 == 0:
                wash = actors.spawn_actor_from_class(unreal.PointLight,
                           position(window_x, sign*(half_width-4), room_floor+2.75))
                wash.set_actor_label(prefix + side + " window interior wash")
                lamp = wash.get_component_by_class(unreal.PointLightComponent)
                lamp.set_mobility(unreal.ComponentMobility.MOVABLE)
                lamp.set_intensity(450)
                lamp.set_attenuation_radius(480)
                lamp.set_cast_shadows(False)

        edge = sign * (half_width - .46)
        outward_yaw = (0 if sign > 0 else 180) if along_x else (-90 if sign > 0 else 90)
        for index in range(sections):
            module_x = start + (index+.5)*span
            strip = fit_bulkhead_part(prefix + side + " window light bar", light_bar,
                                      position(module_x, edge + sign*.122, room_floor+.46),
                                      (span-.30, .255, .31), outward_yaw, lens)
            strip.get_component_by_class(unreal.StaticMeshComponent).set_material(1, metal)
            keep = unreal.AttachmentRule.KEEP_WORLD
            strip.attach_to_actor(island, "", keep, keep, keep, False)
            assert strip.get_attach_parent_actor() == island
            strips.append(strip)
        for station in (742, 766, 795, 824, 853, 882):
            center = position(station, sign*4.55, floor+1)
            fitting = fit_bulkhead_part(prefix + side + " machinery cabinet", cabinet, center,
                                        (5.0, 1.487, 1.955), outward_yaw + 180, metal)
            fitting.get_component_by_class(unreal.StaticMeshComponent).set_material(1, machinery_trim)
            collision = place_mesh(prefix + side + " cabinet collision", cube, center,
                                   dimensions((5, 1.5, 2)), collision=True)
            collision.set_actor_hidden_in_game(True)
    assert len(strips) == 40
    controller.set_editor_property("fixture_lenses", fixtures + strips)
    active = controller.get_editor_property("recovery_active")
    set_launch_lighting(controller, active)
    expected = controller.get_editor_property("recovery_lens_material" if active else "normal_lens_material")
    assert all(strip.get_component_by_class(unreal.StaticMeshComponent).get_material(0) == expected
               for strip in strips)
    unreal.log(f"ORION_LAUNCH_CENTER_ISLAND C++ alert lighting: {'red' if active else 'white'}")


def install_recovery_stair_treads(along_x):
    prefix = "Fenris launch stair tread / "
    scene = actors.get_all_level_actors()
    step = asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/"
                 "Fenris_Corridor_StairStep_01_001")
    for actor in scene:
        if actor.get_actor_label().startswith(prefix):
            assert actors.destroy_actor(actor)
    stairs = [actor for actor in scene if actor.get_actor_label().startswith(
        ("PortBoothStair", "StarboardBoothStair"))]
    port = sum(actor.get_actor_label().startswith("Port") for actor in stairs)
    assert port > 0 and len(stairs) == 2 * port, (port, len(stairs))
    for actor in stairs:
        label = actor.get_actor_label()
        center, extents = actor.get_actor_bounds(False)
        width, run = (extents.y, extents.x) if along_x else (extents.x, extents.y)
        fit_bulkhead_part(prefix + label, step, center,
                          (width / 50, run / 50, extents.z / 50), 90 if along_x else 0)
        actor.set_actor_hidden_in_game(True)
    unreal.log(f"ORION_LAUNCH_FENRIS_STAIRS {port} treads per side")


def configure_interior_collision(mesh):
    # Trace the imported triangles so hollow ribs and apertures stay open.
    body = mesh.get_editor_property("body_setup")
    flag = unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
    if body.get_editor_property("collision_trace_flag") != flag:
        body.set_editor_property("collision_trace_flag", flag)
        assert assets.save_loaded_asset(mesh)


def enable_interior_collision(actor):
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_collision_profile_name("BlockAll")
    actor.set_actor_enable_collision(True)
    assert component.get_collision_enabled() == unreal.CollisionEnabled.QUERY_AND_PHYSICS


def elevator_caution_material():
    name = "M_OrionElevatorCautionDecal"
    path = f"{DEST}/{name}"
    if assets.does_asset_exist(path):
        return asset(path)
    material = tools.create_asset(name, DEST, unreal.Material, unreal.MaterialFactoryNew())
    assert material
    material.set_editor_property("material_domain", unreal.MaterialDomain.MD_DEFERRED_DECAL)
    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    edit = unreal.MaterialEditingLibrary
    color = edit.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
    color.set_editor_property("constant", unreal.LinearColor(.91, .57, .028, 1))
    opacity = edit.create_material_expression(material, unreal.MaterialExpressionConstant)
    opacity.set_editor_property("r", .92)
    assert edit.connect_material_property(color, "", unreal.MaterialProperty.MP_BASE_COLOR)
    assert edit.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material


def build_elevator_deck(prefix, position, dimensions, along_x, floor, bounds, lanes, steel):
    cube = asset("/Engine/BasicShapes/Cube")
    caution = elevator_caution_material()
    front, back, edge = bounds
    lift_front, lift_back, half_width = (front+back)/2 - 15, (front+back)/2 + 15, 13.8

    def slab(label, x0, x1, y0, y1, z):
        assert x0 < x1 and y0 < y1
        place_mesh(prefix + label, cube, position((x0+x1)/2, (y0+y1)/2, z-.50),
                   dimensions((x1-x0, y1-y0, 1)), steel, collision=True)

    def mark(label, x, y, long_size, cross_size):
        decal = actors.spawn_actor_from_class(unreal.DecalActor, position(x, y, floor+.02),
                                             unreal.Rotator(pitch=-90))
        decal.set_actor_label(prefix + label)
        component = decal.get_component_by_class(unreal.DecalComponent)
        world_x, world_y, _ = dimensions((long_size, cross_size, .01))
        component.set_editor_property("decal_size", unreal.Vector(9, world_y*50, world_x*50))
        component.set_decal_material(caution)

    slab("ready room approach deck", front, lift_front, -edge, edge, floor)
    slab("ready room bulkhead deck", lift_back, back, -edge, edge, floor)
    previous = -edge
    for number, lane in enumerate(sorted(lanes), 1):
        lo, hi = lane-half_width, lane+half_width
        slab(f"deck web {number}", lift_front, lift_back, previous, lo, floor)
        # Platform is up in this review, with a clearance seam on all four sides.
        slab(f"flight elevator {number} platform", lift_front+.10, lift_back-.10,
             lo+.10, hi-.10, floor-.04)
        for x in (lift_front-.25, lift_back+.25):
            mark(f"flight elevator {number} end caution", x, lane, .35, 2*half_width+.9)
        for y in (lo-.25, hi+.25):
            mark(f"flight elevator {number} side caution", (lift_front+lift_back)/2, y, 30.0, .35)
        previous = hi
    slab("outboard deck web", lift_front, lift_back, previous, edge, floor)
    assert len(lanes) == 4
    unreal.log("ORION_LAUNCH_ELEVATORS four 30 x 27.6 m cutouts with flush platforms and yellow decals")


def build_bulkhead(level, position, dimensions, along_x, forward_sign, floor, metal, lanes):
    prefix = "Launch bulkhead / "
    scene = actors.get_all_level_actors()
    old = [actor for actor in scene if actor.get_actor_label().startswith(prefix)]
    if old:
        for actor in old:
            assert actors.destroy_actor(actor)
    opening = 715.5
    fighter_inner, fighter_outer = 17.5, 78.4
    person_center, person_clear_width = 82.4, 1.72
    person_lo = person_center - person_clear_width / 2
    person_hi = person_center + person_clear_width / 2
    assert all(fighter_inner < x - 13.8 and x + 13.8 < fighter_outer for x in (31.83, 63.67))
    assert fighter_outer + 2 < person_lo < person_hi < 85
    kit = "/Game/ScifiInteriorBundle/SciFiInterior2/Meshes/"
    wall = asset(kit + "SM_Wall_A_4m")
    cube = asset("/Engine/BasicShapes/Cube")
    kit_yaw = 90 if along_x else 0
    launch = level == LAUNCH_MAP

    def colliders(label, x, y, z, size):
        collision = place_mesh(prefix + label, cube, position(x, y, z), dimensions(size), collision=True)
        collision.set_actor_hidden_in_game(True)

    def panels(side, sign, label, lo, hi, bottom, top):
        span = hi - lo
        # Repeat the kit panel rather than stretching one texture across the opening.
        columns = max(1, int((span + 5.99) / 6))
        rows = max(1, int((top - bottom + 5.99) / 6))
        width, height = span / columns, (top - bottom) / rows
        for column in range(columns):
            for row in range(rows):
                y = lo + (column + .5) * width
                z = bottom + (row + .5) * height
                fit_bulkhead_part(prefix + side + label, wall, position(opening, sign*y, floor+z),
                                  (width + .015, 1.15, height + .015), kit_yaw, mirror=sign < 0)
        center_y = sign * (lo + hi) / 2
        center_z = floor + (bottom + top) / 2
        # The recovery bulkhead has a continuous backing behind the modular panels.
        place_mesh(prefix + side + label + " backing", cube,
                   position(opening - .54, center_y, center_z),
                   dimensions((.60, span + .05, top - bottom + .05)), metal)
        colliders(side + label + " collision", opening, center_y, center_z,
                  (1.55, span, top - bottom))

    door_height = 16.5
    mezzanine_height = 18.0
    wall_edge = 102.0
    glass = asset("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass")
    place_mesh(prefix + " upper deck", cube,
               position(opening - 7, 0, floor + mezzanine_height - .35),
               dimensions((14, 2 * wall_edge, .70)), metal, collision=True)

    for sign, side in ((-1, "Port"), (1, "Starboard")):
        panels(side, sign, " inner wall", 0, fighter_inner, 0, mezzanine_height)
        panels(side, sign, " door header", fighter_inner, fighter_outer, door_height, mezzanine_height)
        panels(side, sign, " personnel jamb", fighter_outer, person_lo, 0, mezzanine_height)
        panels(side, sign, " personnel head", person_lo, person_hi, 2.25, mezzanine_height)
        panels(side, sign, " outboard wall", person_hi, wall_edge, 0, mezzanine_height)

        if not launch:
            center_y = sign * (fighter_inner + fighter_outer) / 2
            bay_width = fighter_outer - fighter_inner
            fit_spaceport_transfer_door(prefix + side, position, opening, center_y,
                                       floor, bay_width, door_height, kit_yaw)
            for index in range(2):
                y = fighter_inner + (index + .5) * bay_width / 2
                colliders(f"{side} recovery style transfer door {index + 1} collision",
                          opening, sign*y, floor + door_height / 2,
                          (1.73, bay_width / 2 + .025, door_height))
            # Seal the tapered corners from inside the door skin.
            place_mesh(prefix + side + " closed fighter door backing", cube,
                       position(opening, center_y, floor + door_height / 2),
                       dimensions((.10, bay_width + .12, door_height)), metal)
        for edge, y in (("inner", fighter_inner - .19), ("outer", fighter_outer + .19)):
            place_mesh(prefix + side + " fighter " + edge + " jamb seal", cube,
                       position(opening, sign*y, floor + door_height / 2),
                       dimensions((3, .40, door_height + .05)), metal, collision=True)
        place_mesh(prefix + side + " outboard wall return", cube,
                   position(opening - .60, sign * (wall_edge - .35), floor + mezzanine_height / 2),
                   dimensions((3.5, 1.20, mezzanine_height + .08)), metal, collision=True)
        for index in range(10):
            span = (wall_edge - 0.0) / 10
            y = sign * (0.0 + (index + .5) * span)
            place_mesh(prefix + side + " upper viewing glass", cube,
                       position(opening - .45, y, floor + mezzanine_height + 2.25),
                       dimensions((.10, span, 4.50)), glass, collision=True)
            place_mesh(prefix + side + " viewing wall mullion", cube,
                       position(opening - .45, sign * (0.0 + index * span), floor + mezzanine_height + 2.25),
                       dimensions((.22, .16, 4.50)), metal)
        for height in (.12, 4.40):
            place_mesh(prefix + side + " viewing wall frame", cube,
                       position(opening - .45, sign * (wall_edge + 0.0) / 2, floor + mezzanine_height + height),
                       dimensions((.24, wall_edge - 0.0, .24)), metal)
        # Join the ready-room roof edge to the bay ceiling and cap the glass ends.
        place_mesh(prefix + side + " upper roof closure", cube,
                   position(opening - .45, sign * wall_edge / 2,
                            floor + (mezzanine_height + 4.45 + 40.60) / 2),
                   dimensions((1.25, wall_edge + .22, 40.60 - mezzanine_height - 4.45)),
                   metal, collision=True)
        place_mesh(prefix + side + " upper outboard closure", cube,
                   position(opening - .45, sign * wall_edge, floor + mezzanine_height + 2.25),
                   dimensions((1.25, .65, 4.55)), metal, collision=True)
        door_yaw = kit_yaw
        if (along_x and sign > 0) or (not along_x and sign < 0):
            door_yaw += 180
        door = actors.spawn_actor_from_class(unreal.PersonnelSlidingDoor,
            position(opening+.72, sign*person_center, floor+1.05), unreal.Rotator(yaw=door_yaw))
        door.set_actor_label(prefix + side + " automatic personnel door")
        fit_fenris_personnel_leaf(door)
        frame = asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/"
                      "Fenris_Corridor_C_Wall_A_300cm_Doorway01_")
        fit_bulkhead_part(prefix + side + " Fenris personnel doorway", frame,
                          position(opening+.73, sign*person_center, floor+1.23),
                          (2.12, .40, 2.46), kit_yaw)
        for edge in (-1, 1):
            place_mesh(prefix + side + " personnel jamb return", cube,
                       position(opening, sign*person_center + edge*(person_clear_width/2 + .16), floor+1.125),
                       dimensions((3.25, .32, 2.25)), metal)
        place_mesh(prefix + side + " personnel head return", cube,
                   position(opening, sign*person_center, floor+2.38),
                   dimensions((3.25, person_clear_width + .64, .26)), metal)
        # Set the sill top to deck height and close the wall depth below the slider.
        place_mesh(prefix + side + " flush personnel sill", cube,
                   position(opening, sign*person_center, floor-.075),
                   dimensions((3.25, person_clear_width + .64, .15)), metal)
        # Connect the launch deck through the sill to a walkable ready-room landing.
        place_mesh(prefix + side + " personnel walkway", cube,
                   position(opening - 5.5, sign*person_center, floor-.16),
                   dimensions((15.0, 3.6, .28)), metal)
        colliders(side + " personnel walkway collision", opening - 5.5,
                  sign*person_center, floor-.22, (15.0, 3.6, .44))

    step = asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/"
                 "Fenris_Corridor_StairStep_01_001")
    steps, run, stair_width = 100, .32, 2.8
    landing = opening - 14
    bottom = landing - steps * run
    ready_room_edge = bottom - 4
    ready_room_steel = launch_floor_material(along_x, forward_sign, ready_room=True)
    build_elevator_deck(prefix, position, dimensions, along_x, floor,
                        (ready_room_edge, opening, wall_edge), lanes, ready_room_steel)
    ceiling = asset(kit + "SM_Ceiling_B_4x4")
    thickness = ceiling.get_bounds().box_extent.z / 50
    rows, columns = 7, 26
    tile_run = (opening - ready_room_edge) / rows
    tile_width = 2 * wall_edge / columns
    ceiling_bottom = floor + mezzanine_height + 4.50
    for row in range(rows):
        x = ready_room_edge + (row + .5) * tile_run
        for column in range(columns):
            y = -wall_edge + (column + .5) * tile_width
            fit_bulkhead_part(prefix + " ready room ceiling tile", ceiling,
                              position(x, y, ceiling_bottom + thickness / 2),
                              (tile_width + .015, tile_run + .015, thickness), kit_yaw)

    for name, y in (("Port", -82.4), ("Center", 0), ("Starboard", 82.4)):
        for index in range(steps):
            x = bottom + (index + .5) * run
            height = mezzanine_height * (index + 1) / steps
            label = f"{name} ready room stair tread {index + 1}"
            fit_bulkhead_part(prefix + label, step, position(x, y, floor + height - .09),
                              (stair_width, run, .18), kit_yaw)
            colliders(label + " collision", x, y, floor + height - .09, (run, stair_width, .18))
        assert abs(bottom + steps * run - landing) < .001

    start, = (actor for actor in scene if isinstance(actor, unreal.PlayerStart))
    start.set_actor_location(position(736, 62, floor+1.15), False, True)
    toward_wall = (180 if forward_sign > 0 else 0) if along_x else (-90 if forward_sign > 0 else 90)
    start.set_actor_rotation(unreal.Rotator(yaw=toward_wall), True)
    start.set_actor_label("Manny - launch tube side of bulkhead")


def create_island_furnishings(position, floor, along_x):
    if assets.does_asset_exist(FURNISHINGS_MAP):
        return  # Preserve furnishings edited in the Levels panel.
    assert levels.new_level(FURNISHINGS_MAP)
    folder = "/Game/OrionMarsOperations/Meshes/Furniture/"
    desk = asset(folder + "SM_OfficeDesk_V2")
    chair = asset(folder + "SM_ChairV4")
    table = asset(folder + "SM_LowTable")
    yaw = 0 if along_x else 90

    def furnish(label, mesh, x, y, deck, proportions, orientation):
        width, depth, height = proportions
        return fit_bulkhead_part(label, mesh, position(x, y, deck+height/2),
                                 (width, depth, height), orientation)

    for i, x in enumerate((756, 785, 815, 845, 875, 903), 1):
        for side, sign in (("Port", -1), ("Starboard", 1)):
            angle = yaw if sign > 0 else yaw+180
            furnish(f"{side} machinery worktable {i}", desk, x, sign*4.4, floor, (2, .90, .93), angle)
            furnish(f"{side} machinery chair {i}", chair, x, sign*3.35, floor, (.58, .57, .91), angle+180)
    viewing_deck = floor+4.60
    for i, x in enumerate((752, 793, 834, 875), 1):
        for side, sign in (("Port", -1), ("Starboard", 1)):
            angle = yaw + (90 if sign < 0 else -90)
            furnish(f"{side} observation table {i}", table, x, sign*6.6,
                     viewing_deck, (1.25, .72, .49), yaw)
            furnish(f"{side} observation chair {i}", chair, x, sign*5.65,
                     viewing_deck, (.58, .57, .91), angle)
    assert levels.save_current_level()
    unreal.log("ORION_ISLAND_FURNISHINGS saved editable machinery and observation furniture sublevel")


def add_island_furnishings():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    streaming = unreal.GameplayStatics.get_streaming_level(world, FURNISHINGS_MAP)
    if not streaming:
        streaming = unreal.EditorLevelUtils.add_level_to_world(
            world, FURNISHINGS_MAP, unreal.LevelStreamingAlwaysLoaded)
    assert streaming


def blast_deflector_material():
    name = "M_OrionBlastDeflector"
    folder = "/Game/Models/Orion/LaunchBay"
    path = f"{folder}/{name}"
    if assets.does_asset_exist(path):
        return asset(path)
    material = tools.create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
    assert material
    edit = unreal.MaterialEditingLibrary
    import struct
    import zlib

    def png_chunk(name, content):
        return (struct.pack(">I", len(content)) + name + content
                + struct.pack(">I", zlib.crc32(name + content)))

    image = Path(unreal.Paths.project_saved_dir()) / "T_OrionBlastDeflectorStripes.png"
    size = 256
    raw = b"".join(b"\x00" + b"".join(bytes((235, 172, 24) if ((x + y) // 32) % 2 else (37, 37, 37))
                                     for x in range(size)) for y in range(size))
    image.write_bytes(b"\x89PNG\r\n\x1a\n"
                      + png_chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
                      + png_chunk(b"IDAT", zlib.compress(raw))
                      + png_chunk(b"IEND", b""))
    if not assets.does_asset_exist(folder + "/T_OrionBlastDeflectorStripes"):
        task = unreal.AssetImportTask()
        task.filename = str(image)
        task.destination_path = folder
        task.factory = unreal.TextureFactory()
        task.automated = True
        task.save = True
        tools.import_asset_tasks([task])
    texture = asset(folder + "/T_OrionBlastDeflectorStripes")
    sample = edit.create_material_expression(material, unreal.MaterialExpressionTextureSample)
    sample.set_editor_property("texture", texture)
    assert edit.connect_material_property(sample, "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
    for value, pin in ((.35, unreal.MaterialProperty.MP_METALLIC), (.63, unreal.MaterialProperty.MP_ROUGHNESS)):
        constant = edit.create_material_expression(material, unreal.MaterialExpressionConstant)
        constant.set_editor_property("r", value)
        assert edit.connect_material_property(constant, "", pin)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material


def furnish_crew_berths(box, furnish, sign_label, position, floor, yaw, prefix):
    mezz = 18.0
    root = "/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/"

    def bathroom_fixture(mesh, label, x, y, size, rotation=0):
        furnish("Bathroom", mesh, label, x, y, size, rotation)

    def shower(label, x, y):
        box(label + " shower tray", x, y, .035, (.80, .75, .07), collision=True)
        fit_bulkhead_part(prefix + label + " shower head", asset(root + "Bathroom/Fenris_Bathroom_ShowerHead"),
                          position(x, y, floor+mezz+2.12), (.21, .21, .22), yaw)

    box("officer cabin divider", 647.5, -8.2, 1.75, (.16, 5.6, 3.5), collision=True)
    for number, x in enumerate((645.0, 650.0), 1):
        label = f"Officer cabin {number}"
        for offset in (-1.66, 1.66):
            box(label + " entry wall", x+offset, -5.43, 1.75, (1.64, .16, 3.5), collision=True)
        box(label + " entry header", x, -5.43, 2.85, (1.72, .16, 1.30), collision=True)
        sign_label("crew berth number", f"OFFICER CABIN {number:02d}", x, -5.32, mezz+2.38, 13, yaw+90)
        for offset in (-1.82, -.68):
            furnish("CrewQuarters", "Prop_BunkBed01", label + " rack", x+offset, -9.55, (1.0, 2.15, 1.82))
        furnish("CrewQuarters", "Panel_BunkAndCupboards01", label + " lockers", x-1.3, -6.0, (1.45, .44, 1.95))
        furnish("CaptainsQuarters", "Prop_OfficeDesk01_", label + " table", x+1.55, -6.47, (1.25, .64, .76))
        box(label + " head privacy wall", x+.43, -9.75, 1.32, (.14, 2.5, 2.64), collision=True)
        box(label + " head return", x+2.10, -8.48, 1.32, (.60, .14, 2.64), collision=True)
        bathroom_fixture("Toilet", label + " toilet", x+1.05, -10.18, (.48, .66, .53))
        shower(label, x+1.98, -10.31)

    # The enlisted washroom is screened off from the racks and entered from
    # the shared room, with a clear passage centered on the existing doorway.
    for offset in (-2.95, 2.95):
        box("communal head partition", 647.5+offset, 8.1, 1.75, (4.1, .16, 3.5), collision=True)
    box("communal head entry header", 647.5, 8.1, 2.85, (1.80, .16, 1.30), collision=True)
    sign_label("crew berth number", "COMMUNAL HEAD", 647.5, 7.98, mezz+2.40, 13, yaw-90)
    for x in (644.2, 645.6, 649.4, 650.8):
        furnish("CrewQuarters", "Prop_BunkBed01", "Enlisted rack", x, 6.3, (1.02, 2.12, 1.82))
    furnish("CrewQuarters", "Panel_BunkAndCupboards01", "Enlisted lockers port", 644.0, 3.65, (2.05, .48, 1.95))
    furnish("CrewQuarters", "Panel_BunkAndCupboards01", "Enlisted lockers starboard", 651.0, 3.65, (2.05, .48, 1.95))
    for x in (643.65, 644.85):
        bathroom_fixture("Toilet", "Communal toilet", x, 10.53, (.48, .66, .53))
        box("communal toilet stall divider", x+.60, 10.23, 1.05, (.10, 1.48, 2.10), collision=True)
    for x in (650.85, 651.98):
        shower("Communal", x, 10.43)
        box("communal shower stall divider", x-.57, 10.30, 1.10, (.10, 1.32, 2.20), collision=True)
    bathroom_fixture("Prop_BathroomSink01_", "Communal basin", 648.50, 10.56, (1.44, .50, .88))


def build_ready_room_aft(base_box, sign_label, light, position, floor, yaw, glass, lens, prefix):
    mezz = 18.0

    def box(name, x, y, z, size, *args, **kwargs):
        return base_box(name, x, y, z+mezz, size, *args, **kwargs)

    base_box("main deck aft bulkhead", 665.2, 0, 9, (.60, 204, 18), collision=True)
    for side in (-1, 1):
        box("plain aft bulkhead", 665.2, side*51.435, 2.25, (.60, 101.13, 4.5), collision=True)
        base_box("plain outboard bulkhead", 690.5, side*102.2, 11.25,
                 (50, .40, 22.5), collision=True)
        for x in (668, 674, 680, 686, 692):
            box("aft walkway glass", x, side*2.5, 2.25, (6, .10, 4.5), glass, True)
            box("aft walkway mullion", x-3, side*2.5, 2.25, (.14, .16, 4.5))
        box("aft walkway top rail", 680, side*2.5, 4.42, (30, .20, .14))
        box("aft walkway bridge spur", 698.5, side*3.5, -.20, (7, 3.5, .40), collision=True)
        # Stop at the rear glazing so a capsule following the glass can pass.
        box("aft walkway bridge guard", 698.225, side*5.26, 2.25, (6.45, .10, 4.5), glass, True)
    box("aft walkway approach deck", 694.5, 0, -.20, (3, 10.5, .40), collision=True)
    box("aft lift landing infill", 696.225, 0, -.20, (2.45, 3.5, .40), collision=True)
    box("aft lift well guard", 697.45, 0, .60, (.11, 3.5, 1.20), glass, True)
    box("aft doorway lintel", 665.2, 0, 3.3, (.60, 1.78, 2.4), collision=True)
    box("aft doorway frame header", 665.2, 0, 2.16, (1.0, 1.78, .12))
    box("aft walkway deck strip", 680.5, 0, -.20, (31, 5, .40), collision=True)
    sign_label("aft doorway title", "CREW SERVICES", 665.58, 0, mezz+2.48, 21, yaw)

    door = actors.spawn_actor_from_class(unreal.PersonnelSlidingDoor,
        position(665.2, 0, floor+mezz+1.05), unreal.Rotator(yaw=yaw+90))
    door.set_actor_label(prefix + "automatic crew bulkhead")
    fit_fenris_personnel_leaf(door)

    # Connect the galley, berths, and medical spaces to the mezzanine.
    box("crew passage deck", 650.5, 0, -.20, (29.4, 6, .40), collision=True)
    box("crew passage ceiling", 650.5, 0, 3.65, (29.4, 6.4, .30), collision=True)
    rooms = ((657.5, -1, "GALLEY"), (647.5, -1, "PILOT BERTHS"),
             (657.5, 1, "MEDBAY"), (647.5, 1, "CREW SERVICES"))
    for number, (x, side, name) in enumerate(rooms, 1):
        box(name + " deck", x, side*7, -.20, (10, 8, .40), collision=True)
        box(name + " ceiling", x, side*7, 3.65, (10, 8, .30), collision=True)
        box(name + " outboard wall", x, side*11, 1.75, (10, .25, 3.50), collision=True)
        box(name + " aft partition", x-5, side*7, 1.75, (.25, 8, 3.50), collision=True)
        for offset in (-2.945, 2.945):
            box(name + " entry shoulder", x+offset, side*3, 1.75, (4.11, .26, 3.50), collision=True)
        box(name + " entry header", x, side*3, 2.80, (1.78, .28, 1.40), collision=True)
        room_door = actors.spawn_actor_from_class(unreal.PersonnelSlidingDoor,
            position(x, side*3, floor+mezz+1.05), unreal.Rotator(yaw=yaw))
        room_door.set_actor_label(prefix + name + " automatic crew bulkhead")
        fit_fenris_personnel_leaf(room_door)
        sign_label(name + " sign", f"M-{number:02d}  {name}", x, side*2.83, mezz+3.17, 18, yaw-side*90)
        box(name + " ceiling fixture", x, side*7, 3.42, (2.5, .27, .10), lens)
        light(name + " lighting", x, side*7, mezz+3.27, 520, 700)
    for side in (-1, 1):
        box("crew passage forward side", 663.75, side*3, 1.75, (2.5, .26, 3.5), collision=True)
        box("crew passage aft side", 639.25, side*3, 1.75, (6.5, .26, 3.5), collision=True)
        box("crew rooms forward partition", 662.5, side*7, 1.75, (.25, 8, 3.5), collision=True)
    box("crew passage aft cap", 636, 0, 1.75, (.26, 6, 3.5), collision=True)
    for x in (642, 652, 662):
        box("crew passage alert hallway strip", x, 0, 3.42, (6.0, .22, .08), lens)
        light("crew passage lighting", x, 0, mezz+3.26, 390, 650)


    for x, length in ((671, 10), (682, 12), (691, 6)):
        box("aft walkway alert hallway strip", x, 0, 4.40, (length, .20, .08), lens)
    for x, caption in ((659.4, "YOU ARE HERE   /   FORWARD JUNCTION<br>GALLEY   |   MEDBAY"),
                       (649.4, "YOU ARE HERE   /   AFT JUNCTION<br>PILOT BERTHS   |   CREW SERVICES")):
        box("crew locator frame", x, -.98, 2.65, (.12, 2.65, .82))
        sign_label("crew locator display", caption, x+.08, -.98, mezz+2.65, 12, yaw)

    root = "/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/"
    def furnish(room, mesh, label, x, y, size, rotation=0):
        prop = fit_bulkhead_part(prefix + label, asset(f"{root}{room}/Fenris_{room}_{mesh}"),
            position(x, y, floor+mezz+size[2]/2), size, yaw+rotation)
        enable_interior_collision(prop)

    furnish("CaptainsQuarters", "Kitchen", "galley counter", 657.5, -10.1, (4.4, .85, 1.0))
    for x in (654.4, 660.6):
        furnish("CaptainsQuarters", "Prop_OfficeDesk01_", "galley mess table", x, -7.6, (1.8, .85, .76))
        for offset in (-1.20, 1.20):
            furnish("CaptainsQuarters", "Prop_BarStool01_001", "galley seat", x+offset, -7.6, (.51, .51, .69))
    furnish_crew_berths(box, furnish, sign_label, position, floor, yaw, prefix)
    for x in (654.4, 660.6):
        furnish("Medbay", "Prop_MedBed01_002", "medbay treatment bed", x, 8.1, (1.0, 2.2, 1.0), 90)
    furnish("Medbay", "Prop_Furniture01_001", "medbay equipment cabinet", 657.5, 10.4, (2.0, .60, 1.80))

    conduit = asset("/Game/OrionMarsOperations/Meshes/Floors_Ceilings/SM_CeilingHoses_A")
    cables = asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Cargo/Fenris_Cargo_Cables")
    for x in (670, 680, 690):
        for side in (-1, 1):
            fit_bulkhead_part(prefix + "aft walkway ceiling conduit", conduit,
                position(x, side*2.14, floor+mezz+4.24), (9.8, .42, .30), yaw)
    for x in (642, 652, 662):
        for side in (-1, 1):
            fit_bulkhead_part(prefix + "crew passage ceiling conduit", conduit,
                position(x, side*2.56, floor+mezz+3.29), (7.1, .36, .29), yaw)
    for x in (654.1, 664.1):
        for side in (-1, 1):
            fit_bulkhead_part(prefix + "crew passage wall cable drop", cables,
                position(x, side*2.81, floor+mezz+2.0), (.38, .18, 2.65), yaw)

    ops = "/Game/OrionMarsOperations/Meshes/Furniture/"
    for label, mesh, x, y, size in (
            ("galley supplies", "SM_Shelves_B", 653.6, -10.15, (1.45, .48, 1.7)),
            ("medbay intake desk", "SM_OfficeDesk_V2", 661.1, 5.8, (1.6, .66, .82))):
        prop = fit_bulkhead_part(prefix + label, asset(ops + mesh),
            position(x, y, floor+mezz+size[2]/2), size, yaw)
        enable_interior_collision(prop)


def build_ready_room_review(position, dimensions, along_x, forward_sign, floor, metal, lanes):
    review = "/Game/ThirdPerson/Maps/OrionReadyRoomReview"
    if not assets.does_asset_exist(review):
        assert assets.duplicate_asset(MAP, review)
    assert levels.load_level(review)
    prefix = "Ready room review / "
    for actor in actors.get_all_level_actors():
        label = actor.get_actor_label()
        if label.startswith(prefix) or (label.startswith("Launch bulkhead / ") and "ready room stair tread" in label):
            assert actors.destroy_actor(actor)

    cube = asset("/Engine/BasicShapes/Cube")
    kit = "/Game/OrionMarsOperations/Meshes/Furniture/"
    desk = asset(kit + "SM_OfficeDesk_V2")
    chair = asset(kit + "SM_ChairV4")
    shelf = asset(kit + "SM_Shelves_B")
    tablet = asset(kit + "SM_TabletComputer")
    partition = asset("/Game/OrionMarsOperations/Meshes/InnerOfficeWalls/SM_InterWall_Side_Full_Solid")
    glass = asset("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass")
    lens = asset("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens")
    screen = asset("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidancePulse")
    yaw = (0 if forward_sign > 0 else 180) if along_x else (90 if forward_sign > 0 else -90)

    exposure = actors.spawn_actor_from_class(unreal.PostProcessVolume, unreal.Vector())
    exposure.set_actor_label(prefix + " walkthrough exposure")
    exposure.set_editor_property("unbound", True)
    exposure.set_editor_property("priority", 50.0)
    settings = exposure.get_editor_property("settings")
    settings.set_editor_property("override_auto_exposure_bias", True)
    settings.set_editor_property("auto_exposure_bias", -1.35)
    settings.set_editor_property("override_bloom_intensity", True)
    settings.set_editor_property("bloom_intensity", .14)
    exposure.set_editor_property("settings", settings)

    def box(name, x, y, z, size, material=metal, collision=False):
        return place_mesh(prefix + name, cube, position(x, y, floor+z),
                          dimensions(size), material, collision=collision)

    floor_name = "M_OrionMezzanineSlate"
    floor_path = DEST + "/" + floor_name
    ready_floor = assets.load_asset(floor_path) if assets.does_asset_exist(floor_path) else None
    edit = unreal.MaterialEditingLibrary
    if not ready_floor:
        ready_floor = tools.create_asset(floor_name, DEST, unreal.Material, unreal.MaterialFactoryNew())
        assert ready_floor

        def expression(cls):
            return edit.create_material_expression(ready_floor, cls)

        world_position = expression(unreal.MaterialExpressionWorldPosition)
        uv = expression(unreal.MaterialExpressionCustom)
        uv.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        world_input = unreal.CustomInput()
        world_input.set_editor_property("input_name", "Position")
        uv.set_editor_property("inputs", [world_input])
        uv.set_editor_property("code", "return Position.xy / float2(180.0, 120.0);")
        assert edit.connect_material_expressions(world_position, "XYZ", uv, "Position")

        color = expression(unreal.MaterialExpressionCustom)
        color.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        tile = unreal.CustomInput()
        tile.set_editor_property("input_name", "TileUV")
        color.set_editor_property("inputs", [tile])
        assert edit.connect_material_expressions(uv, "", color, "TileUV")
        assert edit.connect_material_property(color, "", unreal.MaterialProperty.MP_BASE_COLOR)

        normal_map = expression(unreal.MaterialExpressionTextureSample)
        normal_map.set_editor_property("texture", asset(
            "/Game/OrionMarsOperations/Textures/FloorTextures/T_SciFiFloorSquare_B_2k_N"))
        normal_map.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        assert edit.connect_material_expressions(uv, "", normal_map, "UVs")
        flat = expression(unreal.MaterialExpressionConstant3Vector)
        flat.set_editor_property("constant", unreal.LinearColor(0, 0, 1, 1))
        normal = expression(unreal.MaterialExpressionLinearInterpolate)
        normal.set_editor_property("const_alpha", .12)
        assert edit.connect_material_expressions(flat, "", normal, "A")
        assert edit.connect_material_expressions(normal_map, "RGB", normal, "B")
        assert edit.connect_material_property(normal, "", unreal.MaterialProperty.MP_NORMAL)
    else:
        color = edit.get_material_property_input_node(ready_floor, unreal.MaterialProperty.MP_BASE_COLOR)
    color.set_editor_property("code",
        "float2 p=frac(TileUV); float2 d=min(p,1-p); "
        "float face=smoothstep(0.004,0.013,min(d.x,d.y)); "
        "return lerp(float3(.020,.023,.028),float3(.055,.062,.071),face);")
    for value, pin in ((.10, unreal.MaterialProperty.MP_METALLIC),
                       (.84, unreal.MaterialProperty.MP_ROUGHNESS),
                       (.20, unreal.MaterialProperty.MP_SPECULAR)):
        constant = edit.get_material_property_input_node(ready_floor, pin)
        if not constant:
            constant = edit.create_material_expression(ready_floor, unreal.MaterialExpressionConstant)
            assert edit.connect_material_property(constant, "", pin)
        constant.set_editor_property("r", value)
    edit.recompile_material(ready_floor)
    assert assets.save_loaded_asset(ready_floor)
    for actor in actors.get_all_level_actors():
        label = actor.get_actor_label()
        if label.startswith("Launch bulkhead / ") and any(term in label for term in
                ("approach deck", "bulkhead deck", "deck web", "upper deck", "platform")):
            component = actor.get_component_by_class(unreal.StaticMeshComponent)
            if component:
                component.set_material(0, ready_floor)

    def place_sign(label, text, x, y, height, size, rotation):
        panel = actors.spawn_actor_from_class(unreal.TextRenderActor, position(x, y, floor+height),
                                            unreal.Rotator(yaw=rotation))
        panel.set_actor_label(prefix + label)
        lettering = panel.get_component_by_class(unreal.TextRenderComponent)
        lettering.set_text(text)
        lettering.set_world_size(size)
        lettering.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        lettering.set_text_render_color(unreal.Color(144, 221, 255, 255))

    place_sign("pilot lift wayfinding", "FLIGHT OPERATIONS / LIFT", 705.5, 0, 2.45, 26, yaw)
    place_sign("lift sign", "MEZZANINE", 702.9, 0, 20.6, 23, yaw)
    for side in (-1, 1):
        place_sign("aft bypass sign", "CREW SERVICES", 701.4, side*3.4, 20.75, 21, yaw)
    place_sign("flight operations sign", "FLIGHT OPERATIONS", 714.08, 0, 21.05, 35, yaw+180)

    def room_light(label, x, y, height, intensity, radius):
        lamp = actors.spawn_actor_from_class(unreal.PointLight, position(x, y, floor+height))
        lamp.set_actor_label(prefix + label)
        component = lamp.get_component_by_class(unreal.PointLightComponent)
        component.set_mobility(unreal.ComponentMobility.MOVABLE)
        component.set_intensity(intensity)
        component.set_attenuation_radius(radius)
        component.set_cast_shadows(False)
        component.set_light_color(unreal.LinearColor(.92, .96, 1, 1))

    build_ready_room_aft(box, place_sign, room_light, position, floor, yaw, glass, lens, prefix)

    for x in (675, 692, 708):
        for y in (-75, -38, 0, 38, 75):
            box("overhead work strip", x, y, 22.33, (4.2, .36, .08), lens)
            room_light("overhead work lighting", x, y, 21.7, 4900, 3200)
    for y in (-98, 97.5):
        for x in (673, 682, 691):
            box("workshop task fixture", x, y, 3.85, (1.8, .26, .08), lens)
            room_light("workshop task lighting", x, y, 3.65, 460, 620)
    for y in (-82, -60, -33, 0, 33, 60, 81, 95):
        room_light("mezzanine and lift task lighting", 706.5, y, 21.75, 135, 730)

    # Continue the original bay-facing glass with a second glazed wall on the
    # ready-room side. Leave three access gaps for the lift and stairs.
    glass_x = 701.55
    for lo, hi in ((-102, -97.4), (-94.6, -5.25), (5.25, 94.6), (97.4, 102)):
        panels = max(1, round((hi-lo)/5))
        span = (hi-lo)/panels
        for index in range(panels):
            y = lo + (index+.5)*span
            box("mezzanine rear glass", glass_x, y, 20.25, (.10, span, 4.5), glass, True)
            box("mezzanine rear mullion", glass_x, lo+index*span, 20.25, (.23, .12, 4.5))
        box("mezzanine sill", glass_x, (lo+hi)/2, 18.10, (.22, hi-lo, .20))
        box("mezzanine head rail", glass_x, (lo+hi)/2, 22.38, (.22, hi-lo, .20))

    for sign in (-1, 1):
        box("mezzanine end glass", 708.5, sign*101.8, 20.25, (14.0, .10, 4.50), glass, True)

    # Four 25-riser flights from each end, with level landings for the turns.
    # Keep the lower exits outside the fighter routes and clear of the workshops.
    stair_step = asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/"
                      "Fenris_Corridor_StairStep_01_001")
    for side, direction in (("Port", -1), ("Starboard", 1)):
        for flight in range(4):
            y = direction*(96-flight*3.2)
            heading = -1 if flight%2 == 0 else 1
            x0 = 701.55 if heading == -1 else 694.05
            z0 = 18.0 - flight*4.5
            for index in range(25):
                x = x0 + heading*(index+.5)*.30
                top = z0 - (index+1)*.18
                label = f"{side} flight {flight+1} tread {index+1}"
                if index < 24:
                    fit_bulkhead_part(prefix + label, stair_step, position(x, y, floor+top-.09),
                                      (2.40, .30, .18), yaw+90, ready_floor)
                elif flight < 3:
                    # The last step is part of the landing surface. A second
                    # tread mesh at the same height leaves coplanar steel faces.
                    box(label + " landing lip", x, y, top-.12,
                        (.30, 2.40, .24), ready_floor)
                # At deck level the existing floor supplies the visible surface.
                collider = box(label + " collision", x, y, top-.10, (.30, 2.40, .20), collision=True)
                collider.set_actor_hidden_in_game(True)
                collider.get_component_by_class(unreal.StaticMeshComponent).set_visibility(False, True)
                if index % 5 == 0 or index == 24:
                    for edge in (-1, 1):
                        box(label + " guard post", x, y+edge*1.19, top+.47, (.10, .10, .94), collision=True)
            for edge in (-1, 1):
                rail = place_mesh(prefix + side + " stair handrail", cube,
                                  position(x0+heading*3.75, y+edge*1.19, floor+z0-1.35),
                                  (math.hypot(7.5, 4.5), .095, .095), metal, collision=True)
                rail.set_actor_rotation(unreal.Rotator(
                    yaw=yaw if heading > 0 else yaw+180, pitch=-math.degrees(math.atan2(4.5, 7.5))), True)
            # Each return spans two adjacent lanes. The final landing meets the lower deck.
            if flight < 3:
                landing_x = x0 + heading*8.80
                landing_y = y - direction*1.60
                height = z0 - 4.5
                box(side + " stair turn landing", landing_x, landing_y, height-.12,
                    (2.60, 5.60, .24), ready_floor, True)
                box(side + " landing safety rail", landing_x+heading*1.24, landing_y,
                    height+.56, (.10, 5.60, 1.12), glass, True)
                for edge in (-1, 1):
                    box(side + " landing end guard", landing_x, landing_y+edge*2.75,
                        height+.56, (2.60, .10, 1.12), glass, True)

    for x in (703.3, 705.1, 706.9, 708.7, 710.5):
        box("pilot lift route marker", x, 1.26, .018, (.65, .11, .025), lens)

    # Keep workshops outboard of the four elevator lanes and their taxi routes.
    for side, sign in (("Port", -1), ("Starboard", 1)):
        box(side + " workshop side wall", 682, sign*101.4, 2.25, (35, .45, 4.5), collision=True)
        box(side + " workshop partition", 682, sign*89.6, 2.25, (32, .30, 4.5), collision=True)
        for index, x in enumerate((672, 681, 690), 1):
            fit_bulkhead_part(prefix + f"{side} workshop workbench {index}", desk,
                              position(x, sign*99, floor+.49), (2.4, .90, .98), yaw)
            fit_bulkhead_part(prefix + f"{side} workshop chair {index}", chair,
                              position(x, sign*97.8, floor+.48), (.58, .57, .96), yaw+180)

        for x in (667.5, 695.5):
            fit_bulkhead_part(prefix + side + " workshop parts shelves", shelf,
                              position(x, sign*100.2, floor+1.05), (2.1, .58, 2.1), yaw)

    for y in (-66, -43, 43, 66):
        for offset in (-1.3, 1.3):
            fit_bulkhead_part(prefix + " pilot cubicle partition", partition,
                              position(708.3, y+offset, floor+18.66), (2.25, .12, 1.32), yaw)
        fit_bulkhead_part(prefix + " pilot cubicle desk", desk, position(709, y, floor+18.47),
                          (2.0, .84, .94), yaw)
        fit_bulkhead_part(prefix + " pilot cubicle chair", chair, position(707.95, y, floor+18.46),
                          (.57, .57, .92), yaw+180)
        fit_bulkhead_part(prefix + " pilot cubicle tablet", tablet, position(709, y, floor+18.99),
                          (.33, .25, .08), yaw)

    # Keep the rear glazing aisle continuous from stair to stair. Furnish the
    # forward half of the mezzanine, out of the console and lift approaches.
    lounge_table = asset(kit + "SM_LowTable")
    sofa = asset(kit + "SM_SofaV4")
    lamp_mesh = asset(kit + "SM_ReadingLamp")

    def mezz_prop(label, mesh, x, y, width, depth, height, orientation, base=0.0):
        prop = fit_bulkhead_part(prefix + label, mesh,
                                 position(x, y, floor+18+base+height/2),
                                 (width, depth, height), orientation)
        if base == 0.0:
            enable_interior_collision(prop)
        return prop

    for side, direction in (("Port", -1), ("Starboard", 1)):
        for index, offset in enumerate((26, 55, 77), 1):
            y = 12 if direction == -1 and index == 1 else direction*offset
            label = f"{side} mezzanine lounge {index}"
            mezz_prop(label + " table", lounge_table, 710, y, 1.45, .80, .48, yaw)
            mezz_prop(label + " sofa", sofa, 712.0, y, 2.25, .95, .90, yaw+180)
            for shift in (-1.1, 1.1):
                mezz_prop(label + " chair", chair, 708.55, y+shift, .61, .61, .93, yaw)
            mezz_prop(label + " tablet", tablet, 710, y, .29, .21, .065, yaw+180, .48)
            mezz_prop(label + " lamp", lamp_mesh, 709.95, y+.45, .25, .24, .38, yaw, .48)
        for offset in (35, 84):
            mezz_prop(side + " mezzanine storage", shelf, 713.25, direction*offset,
                      1.55, .46, 1.8, yaw+180)

    for side, direction in (("Port", -1), ("Starboard", 1)):
        for index, offset in enumerate((19, 48, 68, 88), 1):
            y = 6 if direction == -1 and index == 1 else direction * offset
            label = f"{side} mezzanine workstation {index}"
            mezz_prop(label + " desk", desk, 712, y, 1.75, .80, .96, yaw+180)
            mezz_prop(label + " chair", chair, 710.70, y, .60, .60, .93, yaw)
            mezz_prop(label + " tablet", tablet, 711.93, y, .31, .23, .07, yaw, .96)
        for index, offset in enumerate((33, 61, 81), 1):
            y = direction * offset
            label = f"{side} mezzanine planning table {index}"
            mezz_prop(label, desk, 709.15, y, 1.80, .90, .96, yaw)
            for x, rotation in ((708.05, yaw), (710.25, yaw+180)):
                mezz_prop(label + " chair", chair, x, y, .59, .60, .92, rotation)
            mezz_prop(label + " tablet", tablet, 709.15, y, .34, .24, .07, yaw, .96)

    screen_type = unreal.OrionReadyRoomScreen
    for label, y, action in (("Loadout", -11, screen_type.LOADOUT),
                             ("Orion Agents", -6.6, screen_type.AGENTS),
                             ("System View", -2.2, screen_type.SYSTEM),
                             ("Region View", 2.2, screen_type.REGION),
                             ("Sortie Board", 6.6, screen_type.SORTIES),
                             ("Flight Footage", 11, None),
                             ("Sector OOB", 15.4, screen_type.SECTOR_OOB)):
        # Keep the temporary inspection bank entirely on the port side.
        y -= 17.6
        # Flight operations stays on the mezzanine with a clear aisle behind the consoles.
        box(label + " display frame", 714.1, y, 19.55, (.25, 3.4, 2.25), collision=True)
        if action is not None:
            terminal = actors.spawn_actor_from_class(unreal.OrionReadyRoomTerminal,
                position(713.55, y, floor+19.55), unreal.Rotator(yaw=yaw))
            terminal.set_actor_label(prefix + label + " interaction")
            terminal.set_editor_property("screen", action)
        if label == "Flight Footage":
            source_path = DEST + "/FMS_OrionReadyRoomFootage"
            source = assets.load_asset(source_path) if assets.does_asset_exist(source_path) else None
            if not source:
                source = tools.create_asset("FMS_OrionReadyRoomFootage", DEST,
                                            unreal.FileMediaSource, unreal.FileMediaSourceFactoryNew())
                assert source
                source.set_file_path("./Movies/Menu/BattleAttract.mp4")
                assert assets.save_loaded_asset(source)
            plate = actors.spawn_actor_from_class(unreal.MediaPlate,
                position(713.94, y, floor+19.55), unreal.Rotator(yaw=yaw+180))
            plate.set_actor_label(prefix + " Flight Footage screen")
            media = plate.get_editor_property("media_plate_component")
            media.select_media_source_asset(source)
            media.set_editor_property("auto_play", True)
            media.set_editor_property("enable_audio", False)
            assert media.get_selected_media_source() == source
            mesh = plate.get_editor_property("static_mesh_component")
            bounds = mesh.get_editor_property("static_mesh").get_bounds()
            plate.set_actor_scale3d(unreal.Vector(1, 155 / bounds.box_extent.y, 84 / bounds.box_extent.z))
        else:
            box(label + " screen surface", 713.95, y, 19.55, (.04, 3.1, 1.68), screen)
        if action is None:
            place_sign(label + " label", label.upper(), 713.90, y, 20.52, 13, yaw+180)
        place_terminal_workstation(prefix + label, position, y, floor, yaw)
        box(label + " overhead light", 712.70, y, 21.65, (1.5, .55, .07), lens)
        room_light(label + " console task lighting", 712.70, y, 21.47, 115, 550)

    # Split the center deck web around the lower station, so the character
    # lands on the moving platform instead of the original coplanar floor.
    for actor in actors.get_all_level_actors():
        if actor.get_actor_label() == "Launch bulkhead / deck web 3":
            assert actors.destroy_actor(actor)
    lane_edge = abs(sorted(lanes)[1]) - 13.8
    for name, x0, x1, y0, y1 in (
        ("aft", 675.5, 697.5, -lane_edge, lane_edge),
        ("forward", 701.5, 705.5, -lane_edge, lane_edge),
        ("port", 697.5, 701.5, -lane_edge, -1.70),
        ("starboard", 697.5, 701.5, 1.70, lane_edge),
    ):
        box("lift landing deck " + name, (x0+x1)/2, (y0+y1)/2, -.50,
            (x1-x0, y1-y0, 1.0), ready_floor, True)

    # Pilot lift stops flush at the ready-room mezzanine, beside its existing glass wall.
    lift = actors.spawn_actor_from_class(unreal.OrionIslandElevator,
                                         position(699.50, 0, floor-.10), unreal.Rotator(yaw=yaw))
    lift.set_actor_label(prefix + " pilot elevator")
    lift.set_editor_property("travel_centimeters", 1800)
    lift.set_editor_property("speed_centimeters", 270)
    platform = lift.get_editor_property("platform")
    platform.set_static_mesh(cube)
    platform.set_material(0, ready_floor)
    platform.set_relative_scale3d(unreal.Vector(3.88, 3.28, .20))
    for name, height in (("lower_gate", 65), ("upper_gate", 1865)):
        gate = lift.get_editor_property(name)
        gate.set_static_mesh(cube)
        gate.set_material(0, metal)
        gate.set_relative_scale3d(unreal.Vector(.10, 3.4, 1.1))
        gate.set_relative_location(unreal.Vector(200, 0, height), False, True)
    for name, sign in (("cabin_door_port", -1), ("cabin_door_starboard", 1)):
        leaf = lift.get_editor_property(name)
        leaf.set_static_mesh(cube)
        leaf.set_material(0, glass)
        leaf.set_relative_scale3d(unreal.Vector(.065, .8, 2.6))
        leaf.set_relative_location(unreal.Vector(184, sign*123, 140), False, True)
    for side, y in (("Port", -1.70), ("Starboard", 1.70)):
        box(side + " pilot lift well glass", 699.5, y, 9.25, (4.1, .11, 18.5), glass, True)
    box("pilot lift rear well glass", 697.45, 0, 9.25, (.11, 3.5, 18.5), glass, True)

    keep = unreal.AttachmentRule.KEEP_WORLD
    cabin_glass = [box("moving cabin back", 697.60, 0, 1.28, (.08, 3.18, 2.56), glass, True)]
    for y in (-1.60, 1.60):
        cabin_glass.append(box("moving cabin side", 699.50, y, 1.28, (3.86, .06, 2.56), glass, True))
        cabin_glass.append(box("moving cabin handrail", 699.50, y*.91, .96, (3.52, .07, .07)))
    for part in cabin_glass:
        part.get_component_by_class(unreal.StaticMeshComponent).set_mobility(unreal.ComponentMobility.MOVABLE)
        part.attach_to_component(platform, "", keep, keep, keep, False)
        assert part.get_attach_parent_actor() == lift
    unreal.log("ORION_MEZZANINE_ACCESS center glass lift and two four-flight stairs")

    start, = (actor for actor in actors.get_all_level_actors() if isinstance(actor, unreal.PlayerStart))
    start.set_actor_location(position(708.7, 0, floor+19.15), False, True)
    start.set_actor_rotation(unreal.Rotator(yaw=yaw), True)
    start.set_actor_label("Manny - Flight Operations mezzanine")
    console_actions = {str(actor.get_editor_property("screen")) for actor in actors.get_all_level_actors()
                       if isinstance(actor, unreal.OrionReadyRoomTerminal)}
    assert len(lanes) == 4 and len(console_actions) == 6 and levels.save_current_level()
    unreal.log("ORION_READY_ROOM_REVIEW four fighter lifts, two workshops, six displays and one pilot lift")


def main():
    data = json.loads((SOURCE / "fittings.json").read_text(encoding="utf-8"))
    rib = rib_material()
    metal = asset("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothDarkMetal")
    center = import_mesh("OrionLaunchDeck").get_bounds().origin
    along_x = abs(center.x) > abs(center.y)
    forward_sign = 1 if (center.x if along_x else center.y) > 0 else -1
    assert max(abs(center.x), abs(center.y)) > 65000, center

    def position(x, y, z):
        f = forward_sign * x * 100
        return unreal.Vector(f, y * 100, z * 100) if along_x else unreal.Vector(y * 100, f, z * 100)

    def dimensions(size):
        x, y, z = size
        return (x, y, z) if along_x else (y, x, z)

    floor = data["floor"]
    if os.environ.get("SSW_READY_ROOM_REVIEW_ONLY") == "1":
        if not assets.does_asset_exist("/Game/Models/Orion/LaunchBay/M_OrionBlastDeflector"):
            blast_deflector_material()
        build_ready_room_review(position, dimensions, along_x, forward_sign, floor, metal, data["lane_centers"])
        return
    create_island_furnishings(position, floor, along_x)
    support_dimensions = dimensions((224, 70, 1))
    obsolete_frame = "OrionLaunchBulkheadFrame"
    interior = set(data["parts"]) - {obsolete_frame}
    trimmed_parts = {"OrionLaunch" + suffix for suffix in
                     ("CenterSpine", "Deck", "PortWall", "StarboardWall")}
    reimport_trim = os.environ.get("SSW_REIMPORT_LAUNCH_BAY_TRIM") == "1"
    reimport_island = os.environ.get("SSW_REIMPORT_LAUNCH_ISLAND") == "1"
    for name in sorted(interior):
        configure_interior_collision(import_mesh(name, replace=(reimport_trim and name in trimmed_parts)
                                                   or (reimport_island and name == "OrionLaunchCenterSpine")))
    if assets.does_asset_exist(LAUNCH_MAP):
        for name in data["parts"]:
            if "Rib" in name:
                rib_instance(name, rib)
        for level in (MAP, LAUNCH_MAP):
            assert levels.load_level(level)
            solids = set()
            for actor in actors.get_all_level_actors():
                label = actor.get_actor_label()
                if label == obsolete_frame:
                    assert actors.destroy_actor(actor)
                    continue
                if label in interior:
                    enable_interior_collision(actor)
                    solids.add(label)
                if isinstance(actor, unreal.PointLight) and "CeilingLens" in actor.get_actor_label():
                    actor.get_component_by_class(unreal.PointLightComponent).set_intensity(REVIEW_LIGHT_LUMENS)
                if actor.get_actor_label() == "OrionHullWithoutLaunchInterior":
                    actor.get_component_by_class(unreal.StaticMeshComponent).set_material(1, metal)
                if actor.get_actor_label() in ("Port invisible deck collision", "Starboard invisible deck collision"):
                    y = -50 if actor.get_actor_label().startswith("Port") else 50
                    actor.set_actor_location(position(820, y, floor-.5), False, True)
                    actor.set_actor_scale3d(unreal.Vector(*support_dimensions))
            assert solids == interior, interior - solids
            unreal.log(f"ORION_LAUNCH_INTERIOR_COLLISION {level}: {len(solids)} solid meshes")
            finish_center_island(along_x, dimensions, position, floor, metal)
            install_launch_floor_panels(position, floor, along_x)
            install_recovery_ceiling(along_x, dimensions, position)
            install_recovery_stair_treads(along_x)
            build_bulkhead(level, position, dimensions, along_x, forward_sign, floor, metal, data["lane_centers"])
            add_island_furnishings()
            assert levels.save_current_level()
        unreal.log("ORION_LAUNCH_RIB_DETAIL_AND_BULKHEAD_READY")
        return
    names = ["OrionHullWithoutLaunchInterior", *sorted(interior)]
    meshes = {name: import_mesh(name) for name in names}
    hull = [asset("/Game/Models/Orion/Hull"), metal]
    glass = asset("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass")
    white = asset("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens")
    red = asset("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingRedLens")
    idle = asset("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidanceIdle")
    pulse = asset("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidancePulse")
    shield_material = asset("/Game/ThirdPerson/OrionRecoveryArt/M_OrionBayPassageRipple")
    cube = asset("/Engine/BasicShapes/Cube")
    plane = asset("/Engine/BasicShapes/Plane")

    if assets.does_asset_exist(MAP):
        assert levels.load_level(MAP)
        if any(isinstance(a, (unreal.StaticMeshActor, unreal.PlayerStart)) for a in actors.get_all_level_actors()):
            raise RuntimeError("The normal review already contains geometry. Preserve it before regenerating.")
    else:
        assert levels.new_level(MAP)
    for name, mesh in meshes.items():
        instance = rib_instance(name, rib) if "Rib" in name else None
        material = instance or metal
        model = place_mesh(name, mesh, unreal.Vector(), material=material)
        if name in interior:
            enable_interior_collision(model)
        if name == "OrionHullWithoutLaunchInterior":
            component = model.get_component_by_class(unreal.StaticMeshComponent)
            for index, surface in enumerate(hull):
                component.set_material(index, surface)

    for sign, side in ((-1, "Port"), (1, "Starboard")):
        support = place_mesh(side + " invisible deck collision", cube, position(820, sign*50, floor-.5),
                             support_dimensions, collision=True)
        support.set_actor_hidden_in_game(True)
    fixtures, lights = [], []
    guidance = defaultdict(list)
    port_center, starboard_center = launch_tube_centerlines()
    for piece in data["fittings"]:
        name = piece["name"]
        x, y, z = piece["center"]
        if name.startswith(("Lane1Center", "Lane4Center")):
            continue
        marker = name.startswith(("Lane2Center", "Lane3Center"))
        if marker:
            y = port_center if y < 0 else starboard_center
        luminaire = "CeilingLens" in name or "EdgeStrip" in name
        collision = "Booth" in name or "StairGlass" in name
        material = (idle if marker else white if luminaire else glass if "Glass" in name
                    else pulse if "ConsoleScreen" in name else metal)
        actor = place_mesh(name, cube, position(x, y, z), dimensions(piece["size"]), material, collision)
        if marker:
            guidance[round(x, 1)].append(actor)
        if luminaire:
            fixtures.append(actor)
        if "CeilingLens" in name and round(x) % 30 == 0:
            light = actors.spawn_actor_from_class(unreal.PointLight, position(x, y, z-2))
            light.set_actor_label(name + " light")
            component = light.get_component_by_class(unreal.PointLightComponent)
            component.set_mobility(unreal.ComponentMobility.MOVABLE)
            component.set_intensity(REVIEW_LIGHT_LUMENS)
            component.set_attenuation_radius(5200)
            component.set_cast_shadows(False)
            lights.append(light)
    assert len(guidance) == 30 and all(len(markers) == 2 for markers in guidance.values())
    rows = []
    for _, markers in sorted(guidance.items()):
        row = unreal.RecoveryGuidanceRow()
        row.set_editor_property("markers", markers)
        rows.append(row)
    controller = actors.spawn_actor_from_class(unreal.RecoveryBayLighting, position(780, 0, floor))
    controller.set_actor_label("Launch bay lighting and centerline sequence")
    for name, value in (("bay_lights", lights), ("fixture_lenses", fixtures),
                        ("normal_lens_material", white), ("recovery_lens_material", red),
                        ("guidance_rows", rows), ("idle_guidance_material", idle),
                        ("pulse_guidance_material", pulse)):
        controller.set_editor_property(name, value)
    # Use the same passage ripple actor and material as live Orion recovery.
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        rotation = unreal.Rotator(yaw=90 if along_x else 0)
        shield = actors.spawn_actor_from_class(unreal.FlightDeckShield, position(927, sign*49, floor+20), rotation)
        shield.set_actor_label(side + " recovery-style launch shield")
        shield.set_editor_property("half_opening", unreal.Vector2D(4450, 1900))
        surface = shield.get_component_by_class(unreal.StaticMeshComponent)
        surface.set_static_mesh(plane)
        surface.set_material(0, shield_material)
        surface.set_relative_rotation(unreal.Rotator(roll=90), False, True)
        surface.set_relative_scale3d(unreal.Vector(89, 38, 1))
        surface.set_visibility(False)
    start_yaw = (0 if forward_sign > 0 else 180) if along_x else (90 if forward_sign > 0 else -90)
    start = actors.spawn_actor_from_class(unreal.PlayerStart, position(771, 77, floor+1.15),
                                          unreal.Rotator(yaw=start_yaw))
    start.set_actor_label("Manny at launch control booth stairs")
    set_launch_lighting(controller, False)
    finish_center_island(along_x, dimensions, position, floor, metal)
    install_launch_floor_panels(position, floor, along_x)
    install_recovery_ceiling(along_x, dimensions, position)
    install_recovery_stair_treads(along_x)
    build_bulkhead(MAP, position, dimensions, along_x, forward_sign, floor, metal, data["lane_centers"])
    add_island_furnishings()
    assert levels.save_current_level()
    assert assets.duplicate_asset(MAP, LAUNCH_MAP)
    assert levels.load_level(LAUNCH_MAP)
    launch_controller, = (a for a in actors.get_all_level_actors() if isinstance(a, unreal.RecoveryBayLighting))
    set_launch_lighting(launch_controller, True)
    build_bulkhead(LAUNCH_MAP, position, dimensions, along_x, forward_sign, floor, metal, data["lane_centers"])
    assert levels.save_current_level()
    unreal.log("ORION_LAUNCH_MAKEOVER_READY 10 independent ribs, 2 tube centerlines by 30 rows, 2 recovery-style shields")


main()
