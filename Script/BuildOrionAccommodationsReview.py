"""Generate the three-deck Orion accommodations review in carrier-local meters."""
import unreal

BASE = '/Game/ThirdPerson/Maps/OrionFighterTransferReview'
MAP = '/Game/ThirdPerson/Maps/OrionAccommodationsReview'
FOLDER = 'Orion accommodations'
MEZZ = -2.341747139
RISE = 4.2
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)


def asset(path):
    result = assets.load_asset(path)
    assert result, path
    return result


def fenris(room, name):
    return asset(f'/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/{room}/Fenris_{room}_{name}')


def spawn(cls, name, x, y, z, yaw=0):
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(x*100, y*100, z*100),
                                          unreal.Rotator(yaw=yaw))
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


def mesh(name, model, x, y, z, width, length, height, material=None, collision=True):
    actor = spawn(unreal.StaticMeshActor, name, x, y, z)
    bounds = model.get_bounds()
    extent = bounds.box_extent
    scale = unreal.Vector(width*50/extent.x, length*50/extent.y, height*50/extent.z)
    actor.set_actor_scale3d(scale)
    actor.add_actor_world_offset(unreal.Vector(-bounds.origin.x*scale.x, -bounds.origin.y*scale.y,
                                               -bounds.origin.z*scale.z), False, False)
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(model)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    if material:
        component.set_material(0, material)
    return component


def sign(label, x, y, z, yaw):
    actor = spawn(unreal.TextRenderActor, label, x, y, z, yaw)
    text = actor.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(label)
    text.set_world_size(27)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)


def lamp(x, y, z):
    actor = spawn(unreal.PointLight, 'Overhead lighting', x, y, z)
    light = actor.get_component_by_class(unreal.PointLightComponent)
    light.set_intensity(460)
    light.set_attenuation_radius(790)
    light.set_cast_shadows(False)


if assets.does_asset_exist(MAP):
    assert levels.load_level(MAP)
    for actor in actors.get_all_level_actors():
        if str(actor.get_folder_path()) == FOLDER:
            assert actors.destroy_actor(actor)
else:
    assert levels.new_level_from_template(MAP, BASE)

cube = asset('/Engine/BasicShapes/Cube')
slate = asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
steel = asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionLaunchInstancedSteel')
step = fenris('Corridor', 'StairStep_01_001')
rack = fenris('CrewQuarters', 'Prop_BunkBed01')
locker = fenris('CrewQuarters', 'Panel_BunkAndCupboards01')
desk = fenris('CaptainsQuarters', 'Prop_OfficeDesk01_')
seat = fenris('CaptainsQuarters', 'Prop_BarStool01_001')
counter = fenris('CaptainsQuarters', 'Kitchen')
toilet = fenris('Bathroom', 'Toilet')
basin = fenris('Bathroom', 'Prop_BathroomSink01_')
shower = fenris('Bathroom', 'ShowerHead')


def build_wing(deck, z, side):
    enlisted = side > 0
    group = 'CREW' if enlisted else 'OFFICERS'

    def box(name, a, b, c, d, low, high, material=steel):
        assert a < b and c < d and low < high, name
        mesh(name, cube, (a+b)/2, side*(c+d)/2, z+(low+high)/2,
             b-a, d-c, high-low, material)

    def prop(name, model, x, y, size, base=0):
        mesh(name, model, x, side*y, z+base+size[2]/2, *size)

    def wall(name, a, b, c, d):
        box(name, a, b, c, d, 0, 3.6)

    def room(name, low, high, entry):
        wall(name+' bulkhead', 620, 633, high-.09, high+.09)
        wall(name+' entry partition', 632.8, 633, low, entry-1.1)
        wall(name+' entry partition', 632.8, 633, entry+1.1, high)
        box(name+' lintel', 632.8, 633, entry-1.1, entry+1.1, 2.4, 3.6)
        sign(name, 633.04, side*entry, z+2.65, 0)
        for y in (entry-2.4, entry+2.4):
            lamp(626, side*y, z+3.38)

    box('Habitation deck', 620, 636, 3, 51, -.22, 0, slate)
    box('Habitation ceiling', 620, 636, 3, 51, 3.6, 3.8, slate)
    wall('Inboard wing bulkhead', 620, 620.18, 3, 51)
    wall('Outer corridor bulkhead', 635.82, 636, 3, 64)
    wall('Mess near bulkhead', 620, 633, 3, 3.18)
    if deck != 11:
        wall('Corridor end bulkhead', 633, 636, 3, 3.18)
    sign(f'DECK\n{deck}', 635.75, side*5, z+2.7, 180)
    room(group+' MESS', 3, 18, 10.5)
    prop('Mess serving counter', counter, 622, 6.1, (2.6, 4, .95))
    for x in (625.2, 629.8):
        for y in ((6., 10.5, 15.) if enlisted else (8., 14.)):
            prop('Mess table', desk, x, y, (1.1, 2.1, .77))
            for dx in (-.91, .91):
                for dy in (-.6, .6):
                    prop('Mess seat', seat, x+dx, y+dy, (.43, .43, .66))

    room(group+' HEAD', 18, 28, 23)
    fixture_count = 4 if enlisted else 3
    for index in range(fixture_count):
        y = 19.5 + index*2.05
        prop('Head toilet', toilet, 621.25, y, (.60, .51, .60))
        prop('Shower fitting', shower, 631.65, y, (.25, .23, .27), 2.02)
        prop('Shower tray', cube, 631.65, y, (1.2, 1.2, .07))
        box('Toilet privacy partition', 620.25, 622.18, y+.80, y+.89, 0, 2.14)
        box('Shower privacy partition', 630.8, 632.78, y+.80, y+.89, 0, 2.14)
    prop('Shared washbasins', basin, 625.8, 27.5, (3.2, .52, .87))

    for bay in range(3):
        low = 28 + bay*(23/3)
        high = 28 + (bay+1)*(23/3)
        middle = (low+high)/2
        room(f'{group} QUARTERS {deck}-{bay+1:02d}', low, high, middle)
        for x in ((621.4, 624.25, 627.1, 629.95) if enlisted else (621.4, 624.25)):
            prop('Two-person bunk', rack, x, low+1.45, (1.02, 2.12, 1.88))
            prop('Berth locker', locker, x, high-.48, (1.15, .45, 1.9))
        if not enlisted:
            prop('Cabin table', desk, 626.4, high-1.15, (1.28, .73, .76))
            box('Cabin head privacy wall', 628.62, 628.75, high-2.4, high-.1, 0, 2.3)
            prop('Cabin toilet', toilet, 629.65, high-.82, (.5, .64, .57))
            prop('Cabin shower', shower, 631.32, high-.82, (.21, .20, .25), 2.02)
            prop('Cabin shower tray', cube, 631.32, high-.82, (1.1, 1.1, .07))

    box('Stair bypass deck', 633, 636, 51, 64, -.22, 0, slate)
    box('Stair near landing', 629.5, 633, 51, 53, -.22, 0, slate)
    box('Stair far landing', 629.5, 633, 61.4, 64, -.22, 0, slate)
    wall('Stair inboard enclosure', 629.31, 629.5, 51, 64)
    wall('Stair end enclosure', 629.31, 636, 63.82, 64)
    wall('Stair bypass guard', 632.82, 633, 53, 61.4)
    if deck == 10:
        box('Stairwell outer ceiling', 629.31, 636, 51, 64, 3.8, 4.0)
        box('Top deck stair opening guard', 629.5, 633, 52.86, 53, 0, 1.12)
    if deck == 12:
        box('Stairwell bottom closure', 629.31, 633, 53, 61.4, -.22, 0, slate)
    if deck > 10:
        count = 24
        tread = 8.4/count
        for index in range(count):
            y = 53 + (index+.5)*tread
            top = z+(index+1)*RISE/count
            mesh('Fenris stair tread', step, 631.15, side*y, top-.06, 3.3, tread, .12, collision=False)
            collider = mesh('Walkable stair riser', cube, 631.15, side*y, top-.09, 3.3, tread, .18)
            collider.set_visibility(False)
    lamp(631.1, side*53, z+3.3)
    lamp(634.5, side*62, z+3.3)
    for y in range(8, 50, 6):
        lamp(634.5, side*y, z+3.35)


for deck in (12, 11, 10):
    for side in (-1, 1):
        build_wing(deck, MEZZ+(11-deck)*RISE, side)

scene = actors.get_all_level_actors()
for actor in scene:
    label = actor.get_actor_label()
    if 'crew connector wall' in label and actor.get_actor_location().x >= 63000:
        assert actors.destroy_actor(actor)
    elif 'crew connecting wall side-' in label:
        location = actor.get_actor_location()
        scale = actor.get_actor_scale3d()
        start_x = location.x-scale.x*50
        location.x = (start_x+63300)/2
        scale.x = (63300-start_x)/100
        actor.set_actor_scale3d(scale)
        actor.set_actor_location(location, False, False)
    elif label == 'Ready room review / crew passage aft cap':
        assert actors.destroy_actor(actor)

mesh('Habitation crossover threshold', cube, 634.5, 0, MEZZ-.11, 3, 6.06, .22, slate)
mesh('Habitation crossover end bulkhead', cube, 635.91, 0, MEZZ+1.8, .18, 6.06, 3.6, steel)
sign('OFFICERS  /  CREW  /  STAIRS TO DECKS 10 AND 12', 635.5, 0, MEZZ+2.68, 0)
start, = (actor for actor in scene if isinstance(actor, unreal.PlayerStart))
start.set_actor_location(unreal.Vector(63450, 0, (MEZZ+1.05)*100), False, False)
start.set_actor_rotation(unreal.Rotator(yaw=90), False)
assert levels.save_current_level()
unreal.log('ORION_ACCOMMODATIONS_REVIEW saved three decks, 108 berths and 120 mess seats')
