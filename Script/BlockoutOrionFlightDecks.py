"""Add editable flight-deck connections to the Orion walkability map."""

import math
import unreal


BASE_MAP = "/Game/ThirdPerson/Maps/OrionWalkability"
MAP = "/Game/ThirdPerson/Maps/OrionFlightDeckWalkability"
FOLDER = "Orion deck blockout"
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
if not assets.does_asset_exist(MAP) and not assets.duplicate_asset(BASE_MAP, MAP):
    raise RuntimeError(f"Could not duplicate {BASE_MAP}")
if not levels.load_level(MAP):
    raise RuntimeError(f"Could not load {MAP}")

placed = actors.get_all_level_actors()
if any(actor.get_folder_path() == unreal.Name(FOLDER) for actor in placed):
    raise RuntimeError("The deck blockout is already present. Preserve any level edits.")
orion = next(actor for actor in placed if actor.get_actor_label() == "Orion - 2.23 km")
pieces = orion.get_components_by_class(unreal.StaticMeshComponent)
hull = next(part for part in pieces if part.get_name() == "HullMesh")
frame = hull.get_world_transform()
scale = frame.scale3d
rotation = frame.rotation.rotator()
cube = unreal.load_asset("/Engine/BasicShapes/Cube.Cube")
wall_material = unreal.load_asset(
    "/Game/VattalusAssets/Common/Materials/Trimsheet/MI_Trimsheet_Opaque_BlackGrey"
)
recovery_material = unreal.load_asset("/Game/Models/Orion/Hangar.Hangar")


def tiled_fenris_material():
    directory = "/Game/ThirdPerson/Maps/OrionTestMaterials"
    name = "M_OrionFenrisDeckTiles"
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
    repeat.set_editor_property("const_b", 300.0)
    tile = library.create_material_expression(material, unreal.MaterialExpressionFrac, -440, 0)
    trim = library.create_material_expression(material, unreal.MaterialExpressionMultiply, -270, 0)
    trim.set_editor_property("const_b", 0.25)
    sample = library.create_material_expression(material, unreal.MaterialExpressionTextureSample, -100, 0)
    sample.set_editor_property("texture", texture)
    library.connect_material_expressions(coordinates, "", planar, "Input")
    library.connect_material_expressions(planar, "", repeat, "A")
    library.connect_material_expressions(repeat, "", tile, "Input")
    library.connect_material_expressions(tile, "", trim, "A")
    library.connect_material_expressions(trim, "", sample, "UVs")
    library.connect_material_property(sample, "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
    roughness = library.create_material_expression(material, unreal.MaterialExpressionConstant, -100, 230)
    roughness.set_editor_property("r", 0.72)
    library.connect_material_property(roughness, "", unreal.MaterialProperty.MP_ROUGHNESS)
    library.recompile_material(material)
    if not assets.save_loaded_asset(material):
        raise RuntimeError(f"Could not save {path}")
    return material


deck_material = tiled_fenris_material()
for part in pieces:
    if part.get_editor_property("static_mesh") == cube:
        name = part.get_name()
        material = deck_material if "Deck" in name or "FighterElevator" in name else wall_material
        part.set_material(0, material)


def block(label, position, size, material=deck_material):
    actor = actors.spawn_actor_from_class(
        unreal.StaticMeshActor, frame.transform_location(unreal.Vector(*position)), rotation
    )
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(cube)
    mesh.set_material(0, material)
    mesh.set_collision_profile_name("BlockAll")
    actor.set_actor_scale3d(unreal.Vector(
        size[0] * scale.x / 100, size[1] * scale.y / 100, size[2] * scale.z / 100
    ))
    return actor


def floor(label, x0, x1, y0, y1, surface, material=deck_material):
    return block(label, ((x0 + x1) / 2, (y0 + y1) / 2, surface - 0.5),
                 (x1 - x0, y1 - y0, 1), material)


def stairs(label, x, upper_y, lower_z, upper_z, direction):
    count = math.ceil((upper_z - lower_z) * scale.z / 18)
    tread = 30 / scale.y
    for index in range(count):
        surface = lower_z + (upper_z - lower_z) * (index + 1) / count
        y = upper_y + (count - index - 0.5) * tread * direction
        block(f"{label} - tread {index + 1:03d}", (x, y, (surface + lower_z) / 2),
              (4, tread + 0.02, surface - lower_z))
    return count * tread


storage_z = -21.45
launch_z = -10.0043
recovery_z = -19.7

# Hull samples at longitudinal -470 include the enclosed transverse link.
# The launch deck follows the door sill. The rear deck follows the recovery bay floor.
floor("Fighter storage and maintenance deck", -69, 69, -475, 581, storage_z)
floor("Forward service passage under the launch room", -51, 51, 580, 825, storage_z)
for sign, side in ((-1, "Port"), (1, "Starboard")):
    orion.set_bulkhead_door_opening(sign > 0, 1.0)
    x = sign * 47
    floor(f"{side} launch deck at door sill", x - 38, x + 38, 736.5, 782, launch_z)
    stairs(f"{side} launch stair", x, 782, storage_z, launch_z, 1)
    inner, outer = sorted((sign * 67, sign * 306))
    floor(f"{side} enclosed recovery transfer", inner, outer, -475, -465, storage_z)
    rx = sign * 305
    run = stairs(f"{side} recovery stair", rx, -480, storage_z, recovery_z, 1)
    floor(f"{side} recovery stair landing", rx - 4, rx + 4, -480 + run, -465, storage_z)
    floor(f"{side} recovery deck", rx - 45, rx + 45, -675, -480, recovery_z, recovery_material)
    block(f"{side} maintenance workbench", (sign * 55, 410, storage_z + 0.55), (5, 16, 1.1), wall_material)

start = next(actor for actor in placed if actor.get_actor_label() == "Manny - center walkway")
start.set_actor_location(
    frame.transform_location(unreal.Vector(0, 500, storage_z)) + unreal.Vector(0, 0, 110),
    False, False,
)
start.set_actor_label("Manny - fighter storage and maintenance")
for y in (-465, 0, 445, 600, 800):
    light = actors.spawn_actor_from_class(
        unreal.PointLight, frame.transform_location(unreal.Vector(0, y, storage_z + 15))
    )
    light.set_actor_label(f"Maintenance passage light {y}")
    light.set_folder_path(unreal.Name(FOLDER))
    component = light.get_component_by_class(unreal.PointLightComponent)
    component.set_mobility(unreal.ComponentMobility.MOVABLE)
    component.set_intensity(6500)
    component.set_attenuation_radius(12000)
    component.set_cast_shadows(False)

if not levels.save_current_level():
    raise RuntimeError(f"Could not save {MAP}")
unreal.log("ORION_DECK_BLOCKOUT_SAVED")
