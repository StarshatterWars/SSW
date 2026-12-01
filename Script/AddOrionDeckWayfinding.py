"""Add low-saturation compartment colors and high-contrast deck markers."""
from math import cos, radians, sin

import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion deck wayfinding'
MATERIAL_FOLDER = '/Game/ThirdPerson/OrionWayfinding'
PALETTE = {
    'Command': (.080, .153, .160),
    'Medical': (.085, .147, .101),
    'Service': (.140, .122, .161),
    'Recreation': (.169, .130, .077),
    'Accommodation': (.087, .124, .170),
    'Flight': (.171, .091, .080),
    'Freight': (.153, .137, .083),
}
DECKS = (
    ('14', -55., 'Freight', 'CARGO AND FIGHTER TRANSFER'),
    ('13', -20.341747139, 'Flight', 'LAUNCH AND FLIGHT OPERATIONS'),
    ('12', -6.541747139, 'Accommodation', 'QUARTERS AND CREW SERVICES'),
    ('11', -2.341747139, 'Accommodation', 'OPS MEZZANINE AND CREW SERVICES'),
    ('10', 1.858252861, 'Accommodation', 'QUARTERS AND OBSERVATION'),
    ('10A', 6.05, 'Accommodation', 'ACCOMMODATION'),
    ('10B', 10.24, 'Accommodation', 'ACCOMMODATION'),
    ('10C', 14.43, 'Accommodation', 'SHARED MESS AND ACCOMMODATION'),
    ('9', 18.30, 'Recreation', 'LOWER RECREATION AND WINDOW GALLERIES'),
    ('9A', 23.18, 'Recreation', 'RECREATION ACCESS'),
    ('8', 28.25, 'Recreation', 'UPPER RECREATION AND WINDOW GALLERIES'),
    ('7', 38., 'Service', 'TRAINING AND SUPPLY'),
    ('6', 51., 'Medical', 'MEDICAL AND RESEARCH'),
    ('5', 72., 'Flight', 'FLIGHT ADMINISTRATION AND TRAINING'),
    ('4', 109., 'Command', 'COMMAND SUPPORT'),
)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
edit = unreal.MaterialEditingLibrary
assert levels.load_level(MAP)
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)

cube = assets.load_asset('/Engine/BasicShapes/Cube')
assert cube
screen = assets.load_asset('/Game/Models/Orion/LaunchBay/SM_OfficeDesk_Screen_Square')
assert screen
screen_bounds = screen.get_bounding_box()
screen_min = screen_bounds.get_editor_property('min')
screen_max = screen_bounds.get_editor_property('max')


def wall_paint(zone, rgb):
    name = 'M_OrionWayfinding' + zone
    path = f'{MATERIAL_FOLDER}/{name}'
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, MATERIAL_FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    color = edit.create_material_expression(material, unreal.MaterialExpressionConstant3Vector, -230, 0)
    color.set_editor_property('constant', unreal.LinearColor(*rgb, 1.))
    assert edit.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
    roughness = edit.create_material_expression(material, unreal.MaterialExpressionConstant, -230, 130)
    roughness.set_editor_property('r', .72)
    assert edit.connect_material_property(roughness, '', unreal.MaterialProperty.MP_ROUGHNESS)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material


paints = {name: wall_paint(name, color) for name,color in PALETTE.items()}


def spawn(cls, name, x, y, z, yaw):
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(x*100, y*100, z*100), unreal.Rotator(yaw=yaw))
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


def marker(number, area, zone, x, y, floor, yaw, width=2.75):
    # Position local X normal to the wall and local Y along the wall.
    backing = spawn(unreal.StaticMeshActor, f'Deck {number} {zone} paint panel', x,y,floor+1.79,yaw)
    backing.set_actor_scale3d(unreal.Vector(.025,width,1.62))
    mesh = backing.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(cube)
    mesh.set_material(0,paints[zone])
    mesh.set_collision_profile_name('NoCollision')
    mesh.set_cast_shadow(False)
    dx,dy = .016*cos(radians(yaw)), .016*sin(radians(yaw))
    for content, offset, size in (('DECK',2.39,17.), (number,2.12,68.), (area,1.20,13.5)):
        text_actor = spawn(unreal.TextRenderActor, f'Deck {number} {zone} {content}',x+dx,y+dy,floor+offset,yaw)
        text = text_actor.get_component_by_class(unreal.TextRenderComponent)
        text.set_text(content)
        text.set_world_size(size)
        text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
        text.set_text_render_color(unreal.Color(230,234,231,255))


for number,z,zone,caption in DECKS:
    for side in (-1,1):
        marker(number,caption,zone,114.4,side*37.94,z,-side*90,4.6)

# Actual junctions in the current walkthrough. The freight stops above keep
# their own labels, including stops where the rest of the deck is a blockout.
for number,z,caption in (('12',-6.541747139,'CREW QUARTERS / MESSES / MEDBAY'),
                         ('11',-2.341747139,'CREW SERVICES / MESSES / MEDBAY'),
                         ('10',1.858252861,'CREW QUARTERS / MESSES / MEDBAY'),
                         ('10A',6.05,'ACCOMMODATION'),('10B',10.24,'ACCOMMODATION'),
                         ('10C',14.43,'SHARED MESS / ACCOMMODATION'),
                         ('9',18.30,'LOWER WINDOW GALLERIES'),('9A',23.18,'RECREATION ACCESS'),
                         ('8',28.25,'UPPER WINDOW GALLERIES')):
    for side in (-1,1):
        zone = 'Recreation' if number in ('8','9','9A') else 'Accommodation'
        marker(number,caption,zone,635.80,side*60.,z,180,3.65)

for number,z,caption in (('1',173.6,'COMMAND GALLERY'),('2',165.6,'MAIN BRIDGE'),
                         ('3',144.1,'FLEET OPERATIONS')):
    marker(number,caption,'Command',90.,2.984,z,90,3.3)
marker('2','DORSAL CONNECTOR / BRIDGE', 'Command',-385.,7.885,165.6,-90,4.65)
marker('4','COMMAND SUPPORT / CENTRAL CORE', 'Command',-385.,2.984,109.,90,3.65)


def locator(number, side, x, y, floor):
    yaw = side * 90
    height = floor + 1.62
    scale = 74. / (screen_max.z - screen_min.z)
    center_x = (screen_min.x + screen_max.x) / 2
    center_z = (screen_min.z + screen_max.z) / 2
    housing = spawn(unreal.StaticMeshActor, f'Deck {number} locator housing',
                    x + side * screen_min.y / 100, y - side * center_x * scale / 100,
                    height - center_z * scale / 100, yaw)
    housing.set_actor_scale3d(unreal.Vector(scale, 1., scale))
    mesh = housing.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(screen)
    mesh.set_collision_profile_name('NoCollision')
    face_x = x - side * ((screen_max.y - screen_min.y) / 100 + .007)
    display = spawn(unreal.StaticMeshActor, f'Deck {number} locator display',
                    face_x, y, height, 180 if side > 0 else 0)
    display.set_actor_scale3d(unreal.Vector(.008, .62, .62))
    mesh = display.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(cube)
    mesh.set_material(0, display_material)
    mesh.set_collision_profile_name('NoCollision')
    for caption, offset, size in (
        ('YOU ARE HERE', .20, 5.5),
        (f'DECK {number}', .066, 10.),
        ('STARBOARD' if y > 0 else 'PORT', -.057, 6.),
        ('RECREATION GALLERY', -.15, 4.5),
        ('STAIRS / AFT CONNECTOR', -.23, 3.8),
    ):
        label = spawn(unreal.TextRenderActor, f'Deck {number} locator {caption}',
                      face_x - side * .008, y, height + offset, 180 if side > 0 else 0)
        text = label.get_component_by_class(unreal.TextRenderComponent)
        text.set_text(caption)
        text.set_world_size(size)
        text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
        text.set_text_render_color(unreal.Color(191, 233, 231, 255))


display_material = wall_paint('LocatorDisplay', (.008, .021, .026))
matte_cladding = wall_paint('RecCorridorSteel', (.115, .132, .142))
cladding_count = 0
for actor in actors.get_all_level_actors():
    label = actor.get_actor_label()
    if 'inboard corridor cladding' in label or 'inboard wall end cladding' in label:
        mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
        if mesh:
            mesh.set_material(0, matte_cladding)
            cladding_count += 1
for number, floor in (('8', 28.25), ('9', 18.30)):
    for side in (-1, 1):
        for x in (475., 530., 610.):
            # Mount on the corridor side of its inboard cladding.
            # The corridor is outboard of this wall on either side.
            yaw_side = -side
            # locator uses an X-facing mounting plane, so turn the complete
            # assembly a quarter turn around its mounting point for this wall.
            previous = set(actors.get_all_level_actors())
            locator(number, yaw_side, x, side * 174.66, floor)
            for actor in actors.get_all_level_actors():
                if actor in previous:
                    continue
                position = actor.get_actor_location()
                origin_y = side * 17466.
                actor.set_actor_location(
                    unreal.Vector(x * 100 - (position.y - origin_y),
                                  origin_y + position.x - x * 100, position.z), False, False)
                rotation = actor.get_actor_rotation()
                rotation.yaw += 90.
                actor.set_actor_rotation(rotation, False)

assert levels.save_current_level()
unreal.log(f'ORION_DECK_WAYFINDING saved 53 deck markers, 12 square locators and {cladding_count} matte wall panels')
