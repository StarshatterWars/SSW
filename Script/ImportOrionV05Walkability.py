"""Import the full-scale v05 Blender blockout into an isolated test map."""
from pathlib import Path

import unreal


MAP = "/Game/ThirdPerson/Maps/OrionPanelJoinReview"
DEST = "/Game/ThirdPerson/OrionPanelJoinReview"
source = Path(unreal.Paths.project_saved_dir()).resolve() / "Phase6/OrionWalkability/UnrealV05"
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
if assets.does_asset_exist(MAP):
    raise RuntimeError(f"{MAP} already exists")

opts = unreal.FbxImportUI()
opts.import_mesh = True
opts.import_as_skeletal = False
opts.import_materials = False
opts.import_textures = False
opts.automated_import_should_detect_type = False
opts.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
static = opts.static_mesh_import_data
static.auto_generate_collision = False
static.generate_lightmap_u_vs = False
static.combine_meshes = True
static.transform_vertex_to_absolute = True
mesh_types = ("Hull", "Doors", "Decks", "Stairs", "Fixtures", "Overheads", "LaunchCollision")
loaded_meshes = {}
for kind in mesh_types:
    name = f"SM_OrionV05{kind}"
    task = unreal.AssetImportTask()
    task.filename = str(source / f"{name}.fbx")
    task.destination_path = DEST
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = False
    task.options = opts
    task.factory = unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    assert task.imported_object_paths, task.filename
    mesh = assets.load_asset(f"{DEST}/{name}")
    assert mesh
    loaded_meshes[kind] = mesh
    if kind != "Hull":
        body = mesh.get_editor_property("body_setup")
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    assert assets.save_loaded_asset(mesh)
    unreal.log(f"ORION_V05_MESH {kind} {mesh.get_bounds()}")

hull_bounds = loaded_meshes["Hull"].get_bounds()
assert abs(hull_bounds.box_extent.y * 2 - 223000) < 5, hull_bounds
assert levels.new_level(MAP)
orion_hull = assets.load_asset("/Game/Models/Orion/Bulkhead/SM_Orion_Hull_DoorCut")
orion_door = assets.load_asset("/Game/Models/Orion/Bulkhead/SM_Orion_BayDoor_PositiveX")
def tiled_fenris_material():
    directory = DEST
    name = "M_OrionCrewDeckPlating"
    path = f"{directory}/{name}"
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    texture = assets.load_asset("/Game/VattalusAssets/Common/Textures/Trimsheet/T_Trimsheet_D_BlackGrey")
    if not texture:
        raise RuntimeError("Fenris metal trimsheet is required for the test deck")
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, directory, unreal.Material, unreal.MaterialFactoryNew()
    )
    library = unreal.MaterialEditingLibrary
    coordinates = library.create_material_expression(material, unreal.MaterialExpressionWorldPosition, -950, 0)
    planar = library.create_material_expression(material, unreal.MaterialExpressionComponentMask, -780, 0)
    planar.set_editor_property("r", True)
    planar.set_editor_property("g", True)
    repeat = library.create_material_expression(material, unreal.MaterialExpressionDivide, -610, 0)
    repeat.set_editor_property("const_b", 85.0)
    tile = library.create_material_expression(material, unreal.MaterialExpressionFrac, -440, 0)
    trim = library.create_material_expression(material, unreal.MaterialExpressionMultiply, -270, 0)
    trim.set_editor_property("const_b", 0.25)
    sample = library.create_material_expression(material, unreal.MaterialExpressionTextureSample, -100, 0)
    sample.set_editor_property("texture", texture)
    assert library.connect_material_expressions(coordinates, "", planar, "")
    assert library.connect_material_expressions(planar, "", repeat, "A")
    assert library.connect_material_expressions(repeat, "", tile, "")
    assert library.connect_material_expressions(tile, "", trim, "A")
    assert library.connect_material_expressions(trim, "", sample, "UVs")
    assert library.connect_material_property(sample, "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
    roughness = library.create_material_expression(material, unreal.MaterialExpressionConstant, -100, 230)
    roughness.set_editor_property("r", 0.72)
    assert library.connect_material_property(roughness, "", unreal.MaterialProperty.MP_ROUGHNESS)
    library.recompile_material(material)
    if not assets.save_loaded_asset(material):
        raise RuntimeError(f"Could not save {path}")
    return material


def steel_bay_material():
    name = "M_OrionBaySteel"
    library = unreal.MaterialEditingLibrary
    material = assets.load_asset(f"{DEST}/{name}") if assets.does_asset_exist(f"{DEST}/{name}") else None
    if material:
        library.delete_all_material_expressions(material)
    else:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, DEST, unreal.Material, unreal.MaterialFactoryNew()
        )
    world = library.create_material_expression(material, unreal.MaterialExpressionWorldPosition, -850, 0)
    xy = library.create_material_expression(material, unreal.MaterialExpressionComponentMask, -670, 0)
    xy.set_editor_property("r", True)
    xy.set_editor_property("g", True)
    repeat = library.create_material_expression(material, unreal.MaterialExpressionDivide, -480, 0)
    repeat.set_editor_property("const_b", 160.0)
    assert library.connect_material_expressions(world, "", xy, "")
    assert library.connect_material_expressions(xy, "", repeat, "A")
    color = library.create_material_expression(material, unreal.MaterialExpressionConstant3Vector, -220, -200)
    color.set_editor_property("constant", unreal.LinearColor(0.17, 0.19, 0.21, 1))
    # One rectangular plate per repeat. Keep the texture sheet out of the color path.
    repeat.set_editor_property("const_b", 100.0)
    frac = library.create_material_expression(material, unreal.MaterialExpressionFrac, -350, -340)
    assert library.connect_material_expressions(repeat, "", frac, "")
    distance = library.create_material_expression(material, unreal.MaterialExpressionOneMinus, -210, -370)
    assert library.connect_material_expressions(frac, "", distance, "")
    edge = library.create_material_expression(material, unreal.MaterialExpressionMin, -60, -350)
    assert library.connect_material_expressions(frac, "", edge, "A")
    assert library.connect_material_expressions(distance, "", edge, "B")
    edge_x = library.create_material_expression(material, unreal.MaterialExpressionComponentMask, 90, -430)
    edge_y = library.create_material_expression(material, unreal.MaterialExpressionComponentMask, 90, -300)
    edge_x.set_editor_property("r", True)
    edge_y.set_editor_property("g", True)
    assert library.connect_material_expressions(edge, "", edge_x, "")
    assert library.connect_material_expressions(edge, "", edge_y, "")
    nearest = library.create_material_expression(material, unreal.MaterialExpressionMin, 240, -360)
    assert library.connect_material_expressions(edge_x, "", nearest, "A")
    assert library.connect_material_expressions(edge_y, "", nearest, "B")
    seam = library.create_material_expression(material, unreal.MaterialExpressionSmoothStep, 390, -360)
    seam.set_editor_property("const_min", 0.0025)
    seam.set_editor_property("const_max", 0.006)
    assert library.connect_material_expressions(nearest, "", seam, "Value")
    seam_color = library.create_material_expression(material, unreal.MaterialExpressionConstant3Vector, 390, -525)
    seam_color.set_editor_property("constant", unreal.LinearColor(0.065, 0.075, 0.085, 1))
    blend = library.create_material_expression(material, unreal.MaterialExpressionLinearInterpolate, 550, -335)
    assert library.connect_material_expressions(seam_color, "", blend, "A")
    assert library.connect_material_expressions(color, "", blend, "B")
    assert library.connect_material_expressions(seam, "", blend, "Alpha")
    assert library.connect_material_property(blend, "", unreal.MaterialProperty.MP_BASE_COLOR)
    metal = library.create_material_expression(material, unreal.MaterialExpressionConstant, -220, -40)
    metal.set_editor_property("r", 0.5)
    assert library.connect_material_property(metal, "", unreal.MaterialProperty.MP_METALLIC)
    texture_path = "/Game/ScifiInteriorBundle/SciFiInterior2/Textures/T_ScratchedMetal_"
    for suffix, sampler, channel, y in (
        ("Normal", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, "RGB", 120),
        ("Roughness", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR, "R", 400),
    ):
        texture = assets.load_asset(texture_path + suffix)
        assert texture
        sample = library.create_material_expression(material, unreal.MaterialExpressionTextureSample, -240, y)
        sample.set_editor_property("texture", texture)
        sample.set_editor_property("sampler_type", sampler)
        assert library.connect_material_expressions(repeat, "", sample, "UVs")
        if suffix == "Normal":
            assert library.connect_material_property(sample, channel, unreal.MaterialProperty.MP_NORMAL)
        else:
            roughness = library.create_material_expression(material, unreal.MaterialExpressionLinearInterpolate, 0, y)
            roughness.set_editor_property("const_a", 0.58)
            roughness.set_editor_property("const_b", 0.83)
            assert library.connect_material_expressions(sample, channel, roughness, "Alpha")
            assert library.connect_material_property(roughness, "", unreal.MaterialProperty.MP_ROUGHNESS)
    library.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material


bay_steel = steel_bay_material()
fenris_deck = tiled_fenris_material()
fenris_trim = assets.load_asset("/Game/VattalusAssets/Common/Materials/Trimsheet/MI_Trimsheet_Opaque_BlackGrey")
orion_materials = {str(slot.material_slot_name).lower(): slot.material_interface
                   for slot in orion_hull.get_editor_property("static_materials")}
for kind, mesh in loaded_meshes.items():
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector())
    actor.set_actor_label(f"Orion v05 {kind}")
    part = actor.get_component_by_class(unreal.StaticMeshComponent)
    part.set_static_mesh(mesh)
    part.set_collision_profile_name("NoCollision" if kind == "Hull" else "BlockAll")
    if kind == "LaunchCollision":
        part.set_visibility(False)
        continue
    for slot, entry in enumerate(mesh.get_editor_property("static_materials")):
        if "orionbaysteel" in str(entry.material_slot_name).lower():
            material = bay_steel
            unreal.log(f"ORION_STEEL_SLOT {kind} {entry.material_slot_name}")
        elif kind == "Hull":
            material = orion_materials.get(str(entry.material_slot_name).lower(), orion_hull.get_material(0))
        elif kind == "Doors":
            material = orion_door.get_material(0)
        elif kind in ("Decks", "Stairs"):
            material = fenris_deck
        else:
            material = fenris_trim
        if material:
            part.set_material(slot, material)

unit = 2230 / 2381.7743 * 100


def point(x, y, z):
    return unreal.Vector(x * unit, y * unit, z * unit)


start = actors.spawn_actor_from_class(
    unreal.PlayerStart, point(-368, -474.6, -21.45) + unreal.Vector(0, 0, 110),
    unreal.Rotator(yaw=-90),
)
start.set_actor_label("Manny - port recovery stair approach")

for x, y, z in (
    (-305, -470, -9), (305, -470, -9), (-305, -555, -9), (305, -555, -9),
    (-180, -405, -4), (180, -405, -4), (0, -405, -4), (0, -250, -4),
    (0, 0, 0), (0, 240, 0), (0, 470, 0), (0, 700, 0),
):
    light = actors.spawn_actor_from_class(unreal.PointLight, point(x, y, z))
    light.set_actor_label("Orion test work light")
    comp = light.get_component_by_class(unreal.PointLightComponent)
    comp.set_mobility(unreal.ComponentMobility.MOVABLE)
    comp.set_intensity(12000)
    comp.set_attenuation_radius(11500)
    comp.set_cast_shadows(False)

cube = unreal.load_asset("/Engine/BasicShapes/Cube.Cube")
bay_scale = 2230 / 2381.7743
# Closed, simple box collision backs the thin legacy polygons for moving landings.
def support(label, x, y, top, width, length):
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,
        unreal.Vector(x, y, top - 1) * (100 * bay_scale))
    actor.set_actor_label(label)
    actor.set_actor_scale3d(unreal.Vector(width, length, 2) * bay_scale)
    mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(cube)
    mesh.set_collision_profile_name("BlockAll")
    mesh.set_visibility(False)
    assert mesh.get_collision_enabled() == unreal.CollisionEnabled.QUERY_AND_PHYSICS

support("Original launch deck continuous safety collision", 0, 858, -21.77, 190, 472)
for sign in (-1, 1):
    support(f"Original recovery deck safety collision {sign}", sign * 305,
            -521.5, -21.77, 159, 277)

def add_bay_gap_panels():
    # Keep these below the original deck skin so they only show through open seams.
    for label, x, width, start_y, end_y in (
        ("Launch centre seam", 0, 35, 736.6, 1080),
        ("Port outer deck seam", -88, 6, 752, 1080),
        ("Starboard outer deck seam", 88, 6, 752, 1080),
    ):
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,
            point(x, (start_y + end_y) / 2, -22.03))
        actor.set_actor_label(label)
        actor.set_actor_scale3d(unreal.Vector(width, end_y - start_y, 0.5) * bay_scale)
        mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
        mesh.set_static_mesh(cube)
        mesh.set_material(0, bay_steel)
        mesh.set_collision_profile_name("NoCollision")

    # The original bay lights do not illuminate a Manny-scale view end to end.
    for y in (770, 830, 890, 950, 1010, 1060):
        for x in (-47, 47):
            actor = actors.spawn_actor_from_class(unreal.PointLight, point(x, y, -13))
            actor.set_actor_label("Launch deck work light")
            light = actor.get_component_by_class(unreal.PointLightComponent)
            light.set_mobility(unreal.ComponentMobility.MOVABLE)
            light.set_intensity(3400)
            light.set_attenuation_radius(5500)
            light.set_cast_shadows(False)


add_bay_gap_panels()
def add_recovery_side_details():
    kit = "/Game/ScifiInteriorBundle/ScifiInteriorPack/Meshes/"
    wall = assets.load_asset(kit + "SM_Wall_A")
    pipe = assets.load_asset(kit + "SM_Pipeline_A")
    assert wall and pipe

    def fit_detail(mesh_asset, label, x, y, z, width_m, length_m, height_m):
        bounds = mesh_asset.get_bounds()
        size = bounds.box_extent * 2
        scale = unreal.Vector(width_m * 100 / max(1, size.x),
                              length_m * 100 / max(1, size.y),
                              height_m * 100 / max(1, size.z))
        center = bounds.origin
        origin = point(x, y, z) - unreal.Vector(center.x * scale.x, center.y * scale.y, center.z * scale.z)
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, origin)
        actor.set_actor_label(label)
        actor.set_actor_scale3d(scale)
        mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
        mesh.set_static_mesh(mesh_asset)
        mesh.set_collision_profile_name("NoCollision")

    for sign, bay in ((-1, "Port"), (1, "Starboard")):
        for lane_edge, x in (("inboard", 200), ("outboard", 362)):
            guard = actors.spawn_actor_from_class(unreal.StaticMeshActor, point(sign * x, -565, -18.0))
            guard.set_actor_label(f"{bay} {lane_edge} invisible recovery side collider")
            guard.set_actor_scale3d(unreal.Vector(1.25, 120, 8) * bay_scale)
            component = guard.get_component_by_class(unreal.StaticMeshComponent)
            component.set_static_mesh(cube)
            component.set_collision_profile_name("BlockAll")
            component.set_visibility(False)
            assert component.get_collision_enabled() == unreal.CollisionEnabled.QUERY_AND_PHYSICS

            facing_into_bay = 1 if lane_edge == "inboard" else -1
            detail_x = sign * (x + 2.0 * facing_into_bay)
            for y in (-608, -584, -560, -536):
                fit_detail(wall, f"{bay} {lane_edge} service panel", detail_x, y, -20.25, 0.6, 2.5, 2.5)
                fit_detail(pipe, f"{bay} {lane_edge} service conduit", detail_x, y, -18.55, 0.35, 4.0, 0.4)
                light_actor = actors.spawn_actor_from_class(unreal.PointLight,
                    point(sign * (x + 4.5 * facing_into_bay), y, -17.7))
                light_actor.set_actor_label(f"{bay} recovery service light")
                light = light_actor.get_component_by_class(unreal.PointLightComponent)
                light.set_intensity(1800)
                light.set_attenuation_radius(1400)
                light.set_cast_shadows(False)


add_recovery_side_details()
def add_recovery_guidance():
    library = unreal.MaterialEditingLibrary
    shell = "/Game/ThirdPerson/OrionRecoveryMarkings"
    def paint(name, color, glow=0):
        material = assets.load_asset(f"{shell}/{name}") if assets.does_asset_exist(f"{shell}/{name}") else None
        if material:
            return material
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, shell, unreal.Material, unreal.MaterialFactoryNew())
        fill = library.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
        fill.set_editor_property("constant", color)
        assert library.connect_material_property(fill, "", unreal.MaterialProperty.MP_BASE_COLOR)
        if glow:
            signal = library.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
            signal.set_editor_property("constant", unreal.LinearColor(color.r * glow, color.g * glow, color.b * glow, 1))
            assert library.connect_material_property(signal, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        library.recompile_material(material)
        assert assets.save_loaded_asset(material)
        return material

    stripe = paint("M_RecoveryDeckStripe", unreal.LinearColor(0.57, 0.67, 0.75, 1))
    stop = paint("M_RecoveryStopMarking", unreal.LinearColor(0.85, 0.39, 0.035, 1))
    signal = paint("M_RecoveryGuidanceLight", unreal.LinearColor(0.10, 0.65, 0.95, 1), 2)

    def mark(label, x, y, width, length, material, height=0.01):
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, point(x, y, -21.72 + height / 2))
        actor.set_actor_label(label)
        actor.set_actor_scale3d(unreal.Vector(width, length, height) * bay_scale)
        part = actor.get_component_by_class(unreal.StaticMeshComponent)
        part.set_static_mesh(cube)
        part.set_material(0, material)
        part.set_collision_profile_name("NoCollision")

    for sign, bay in ((-1, "Port"), (1, "Starboard")):
        for y in range(-625, -518, 12):
            mark(f"{bay} recovery centreline", sign * 277, y, 0.25, 5, stripe)
            for x in (228, 326):
                mark(f"{bay} recovery guidance light", sign * x, y, 0.52, 1, signal, 0.05)
        for x in range(234, 323, 8):
            mark(f"{bay} recovery stop line", sign * x, -513, 5.0, 0.38, stop)


add_recovery_guidance()
def fit_bay_kit_piece(mesh_asset, label, x, y, z, width, depth, height, solid=False, yaw=0):
    bounds = mesh_asset.get_bounds()
    size = bounds.box_extent * 2
    scale = unreal.Vector(width * 100 * bay_scale / max(1, size.x),
                          depth * 100 * bay_scale / max(1, size.y),
                          height * 100 * bay_scale / max(1, size.z))
    center = unreal.Vector(bounds.origin.x * scale.x, bounds.origin.y * scale.y, bounds.origin.z * scale.z)
    if yaw == 180:
        center = unreal.Vector(-center.x, -center.y, center.z)
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, point(x, y, z) - center,
                                          unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_actor_scale3d(scale)
    part = actor.get_component_by_class(unreal.StaticMeshComponent)
    part.set_static_mesh(mesh_asset)
    part.set_collision_profile_name("BlockAll" if solid else "NoCollision")
    return actor


def add_recovery_doors():
    kit = "/Game/ScifiInteriorBundle/SciFiInterior2/Meshes/"
    wall = assets.load_asset(kit + "SM_Wall_A_4m")
    doorway = assets.load_asset(kit + "SM_Doorway")
    slider = assets.load_asset(kit + "SM_Door")
    heavy = assets.load_asset("/Game/Models/Orion/Bulkhead/SM_Orion_BayDoor_PositiveX")
    assert wall and doorway and slider and heavy
    floor_z = -21.73
    header_z = floor_z + 36.5
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        y = -398
        for x in range(192, 369, 8):
            fit_bay_kit_piece(wall, f"{side} divider header panel", sign * x, y, header_z + 3,
                              8, 2, 6)
        fit_bay_kit_piece(cube, f"{side} divider header collision", sign * 280, y,
                          header_z + 3, 184, 1, 6, True).set_actor_hidden_in_game(True)
        for center in (201, 353):
            for x in (center - 9, center + 9):
                for row in range(6):
                    fit_bay_kit_piece(wall, f"{side} divider wall panel", sign * x, y,
                                      floor_z + (row + .5) * 6, 13.5, 1.35, 6)
                fit_bay_kit_piece(cube, f"{side} divider jamb collision", sign * x, y,
                                  floor_z + 18, 13.5, 1, 36, True).set_actor_hidden_in_game(True)
            for row in range(6):
                fit_bay_kit_piece(wall, f"{side} personnel doorway infill", sign * center, y,
                                  floor_z + 2.55 + (row + .5) * 5.6, 4.5, 1.35, 5.6)
            fit_bay_kit_piece(cube, f"{side} personnel doorway lintel collision", sign * center, y,
                              floor_z + 19.5, 4.5, 1, 34, True).set_actor_hidden_in_game(True)
            fit_bay_kit_piece(doorway, f"{side} personnel slider frame", sign * center, y - .8,
                              floor_z + 1.26, 2.6, .65, 2.52)
            fit_bay_kit_piece(slider, f"{side} personnel slider open leaf", sign * (center + 2.12),
                              y - .48, floor_z + 1.12, 1.85, .21, 2.24)
            inward = 1 if center < 277 else -1
            fit_bay_kit_piece(heavy, f"{side} heavy hangar door open leaf", sign * (center - inward * 10),
                              y - 2, floor_z + 17.7, 11, 1.85, 35.4, True)
        for x in (216, 338):
            lamp = actors.spawn_actor_from_class(unreal.PointLight, point(sign * x, y - 8, 5))
            lamp.set_actor_label(f"{side} divider light")
            light = lamp.get_component_by_class(unreal.PointLightComponent)
            light.set_intensity(6500)
            light.set_attenuation_radius(5200)
            light.set_cast_shadows(False)


add_recovery_doors()
def add_recovery_control_rooms():
    wall = assets.load_asset("/Game/VattalusAssets/Common/Materials/Trimsheet/MI_Trimsheet_Opaque_BlackGrey")
    deck = assets.load_asset("/Game/ThirdPerson/OrionPanelJoinReview/M_OrionBaySteel")
    glass = assets.load_asset("/Game/ScifiInteriorBundle/SciFiInterior2/Materials/MI_Window_Glass")
    terminal = assets.load_asset("/Game/ScifiInteriorBundle/SciFiInterior2/Meshes/SM_Terminal")
    assert wall and deck and glass and terminal

    def box(label, x, y, z, width, length, height, material, visible=True):
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, point(x, y, z))
        actor.set_actor_label(label)
        actor.set_actor_scale3d(unreal.Vector(width, length, height) * bay_scale)
        mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
        mesh.set_static_mesh(cube)
        mesh.set_material(0, material)
        mesh.set_collision_profile_name("BlockAll")
        mesh.set_visibility(visible)

    floor_z = -21.73
    room_z = -14.2
    back_y, front_y = -488, -475
    stair_x = 345.5
    steps = 42
    tread = 0.32
    stair_start = front_y + steps * tread
    step_mesh = assets.load_asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/Fenris_Corridor_StairStep_01_001")
    assert step_mesh
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        for index in range(steps):
            rise = (room_z - floor_z) * (index + 1) / steps
            box(f"{side} recovery control stair {index + 1:02}", sign * stair_x,
                stair_start - (index + .5) * tread, floor_z + rise / 2,
                3.2, tread, rise, deck, False)
            fit_bay_kit_piece(step_mesh, f"{side} recovery control kit tread", sign * stair_x,
                              stair_start - (index + .5) * tread, floor_z + rise - .085,
                              3.2, tread, .17, yaw=180)
        for rail_x in (stair_x - 1.65, stair_x + 1.65):
            # Low side walls keep a pilot on the open stair without blocking the lane.
            for index in range(0, steps, 3):
                rise = (room_z - floor_z) * (index + 3) / steps
                box(f"{side} control stair rail", sign * rail_x,
                    stair_start - (index + 1.5) * tread, floor_z + rise + .52,
                    .12, 3 * tread, 1.04, glass)

        center_y = (back_y + front_y) / 2
        box(f"{side} control room floor", sign * 350, center_y, room_z - .24, 14, 13, .48, deck)
        box(f"{side} control room roof", sign * 350, center_y, room_z + 3.4, 14, 13, .3, wall)
        box(f"{side} control room outer wall", sign * 357, center_y, room_z + 1.65, .25, 13, 3.3, wall)
        box(f"{side} control room front wall", sign * 350, back_y, room_z + 1.65, 14, .25, 3.3, wall)
        box(f"{side} control room entry wall", sign * 352.2, front_y, room_z + 1.65, 9.5, .25, 3.3, wall)
        box(f"{side} control room window sill", sign * 343, center_y, room_z + .45, .3, 13, .9, wall)
        box(f"{side} control room glass", sign * 343, center_y, room_z + 2.05, .08, 13, 2.30, glass)
        for y in (-487.9, -483.5, -479.1, -475.1):
            box(f"{side} control room window mullion", sign * 343, y, room_z + 2.05, .30, .18, 2.30, wall)
        for y in (-484, -478):
            actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,
                point(sign * 345.0, y, room_z), unreal.Rotator(yaw=180 if sign > 0 else 0))
            actor.set_actor_label(f"{side} recovery control terminal")
            mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
            mesh.set_static_mesh(terminal)
            mesh.set_collision_profile_name("NoCollision")
            lamp = actors.spawn_actor_from_class(unreal.PointLight, point(sign * 350, y, room_z + 2.8))
            lamp.set_actor_label(f"{side} recovery control room light")
            light = lamp.get_component_by_class(unreal.PointLightComponent)
            light.set_intensity(400)
            light.set_attenuation_radius(950)
            light.set_cast_shadows(False)


add_recovery_control_rooms()

def add_divider_thresholds():
    deck = assets.load_asset("/Game/ThirdPerson/OrionPanelJoinReview/M_OrionBaySteel")
    assert deck
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        threshold = fit_bay_kit_piece(cube, f"{side} visible bulkhead threshold", sign * 277,
                                      -403, -22.035, 181, 48, .5)
        threshold.get_component_by_class(unreal.StaticMeshComponent).set_material(0, deck)
        for x in (201, 277, 353):
            actor = actors.spawn_actor_from_class(unreal.PointLight, point(sign * x, -408, -12))
            actor.set_actor_label(f"{side} divider threshold work light")
            light = actor.get_component_by_class(unreal.PointLightComponent)
            light.set_intensity(2200)
            light.set_attenuation_radius(2300)
            light.set_cast_shadows(False)


add_divider_thresholds()
def set_ready_room_spawn_and_bay_walls():
    starts = actors.get_all_level_actors()
    for start in starts:
        if isinstance(start, unreal.PlayerStart):
            start.set_actor_location(point(305, -375, -21.745) + unreal.Vector(0, 0, 112), False, True)
            start.set_actor_rotation(unreal.Rotator(yaw=-90), True)
            start.set_actor_label("Manny - starboard fighter ready room")
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        for label, x, start_y, end_y in (
            ("inboard approach", 200, -647, -625),
            ("inboard recovery wall", 200, -505, -399),
            ("outboard approach", 362, -647, -625),
            ("outboard wall below stairs", 362, -505, -496),
            ("outboard wall ahead of stairs", 362, -451, -399),
        ):
            actor = fit_bay_kit_piece(cube, f"{side} {label} walk collision",
                                      sign * x, (start_y + end_y) / 2, -15,
                                      1.5, end_y - start_y, 14, True)
            actor.set_actor_hidden_in_game(True)


set_ready_room_spawn_and_bay_walls()
def close_recovery_bulkhead_wall_gaps():
    backing = assets.load_asset("/Game/ThirdPerson/OrionRecoveryMarkings/M_RecoveryDeckStripe")
    kit = assets.load_asset("/Game/ScifiInteriorBundle/SciFiInterior2/Meshes/SM_Wall_A_4m")
    assert backing and kit
    floor_z = -21.73

    def panel(label, x, z, width, height):
        actor = fit_bay_kit_piece(cube, label, x, -397.9, z, width, 0.65, height, True)
        actor.get_component_by_class(unreal.StaticMeshComponent).set_material(0, backing)

    for sign, side in ((-1, "Port"), (1, "Starboard")):
        # Back the kit panels and close the space up to the existing side ribs.
        for start_x, end_x in ((174, 199.7), (202.3, 216.75),
                               (337.25, 351.7), (354.3, 380)):
            panel(f"{side} continuous divider wall backing", sign * (start_x + end_x) / 2,
                  floor_z + 18.25, end_x - start_x, 36.5)
        for x in (201, 353):
            panel(f"{side} solid wall over personnel door", sign * x,
                  floor_z + (2.48 + 36.5) / 2, 2.6, 36.5 - 2.48)
        panel(f"{side} ceiling-to-divider closure", sign * 277,
              19, 206, 8.52)
        for edge in (180, 374):
            for row in range(6):
                fit_bay_kit_piece(kit, f"{side} divider rib-end return", sign * edge, -398.35,
                                  floor_z + (row + .5) * 6, 11.8, .65, 6)


close_recovery_bulkhead_wall_gaps()
def add_restored_ribs():
    directory = "/Game/ThirdPerson/OrionRestoredRibs"
    original_material = assets.load_asset("/Game/Models/Orion/Hangar.Hangar")
    assert original_material
    for name, invisible in (("RestoredRibs", False), ("RibCollision", True)):
        asset_name = f"SM_OrionV05{name}"
        task = unreal.AssetImportTask()
        task.filename = str(source / f"{asset_name}.fbx")
        task.destination_path = directory
        task.destination_name = asset_name
        task.automated = True
        task.replace_existing = False
        options = unreal.FbxImportUI()
        options.import_mesh = True
        options.import_materials = False
        options.import_textures = False
        options.automated_import_should_detect_type = False
        options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
        options.static_mesh_import_data.auto_generate_collision = False
        options.static_mesh_import_data.combine_meshes = True
        task.options = options
        task.factory = unreal.FbxFactory()
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        asset = assets.load_asset(f"{directory}/{asset_name}")
        assert asset and task.imported_object_paths
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector())
        actor.set_actor_label("Orion original ribs - invisible collision" if invisible else "Orion restored original ribs")
        component = actor.get_component_by_class(unreal.StaticMeshComponent)
        if invisible:
            body = asset.get_editor_property("body_setup")
            body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
            body.set_editor_property("double_sided_geometry", True)
        component.set_static_mesh(asset)
        if invisible:
            component.set_collision_profile_name("BlockAll")
            component.set_visibility(False)
            assert component.get_collision_enabled() == unreal.CollisionEnabled.QUERY_AND_PHYSICS
        else:
            component.set_collision_profile_name("NoCollision")
            component.set_material(0, original_material)
        assert assets.save_loaded_asset(asset)
        unreal.log(f"ORION_RIB_ASSET {name} {asset.get_bounds()}")


add_restored_ribs()
assert levels.save_current_level()
unreal.log(f"ORION_V05_MAP_SAVED {MAP}")

