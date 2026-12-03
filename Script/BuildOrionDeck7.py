"""Connect the Deck 8 accommodation stair to a walkable Deck 7 blockout."""
from math import ceil

import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion Deck 7 access'
DECK_8 = 28.25
DECK_7 = 38.
LEVELS = (1.858252861, 6.05, 10.24, 14.43, 18.30, 23.18, DECK_8)
LEVEL_NUMBERS = ('10', '10A', '10B', '10C', '9', '9A', '8')

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
cube = assets.load_asset('/Engine/BasicShapes/Cube')
steel = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
step = assets.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/'
                         'Fenris_Corridor_StairStep_01_001')
assert cube and steel and step


def spawn(cls, label, x, y, z, yaw=0):
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(x*100,y*100,z*100), unreal.Rotator(yaw=yaw))
    actor.set_actor_label('Deck 7 / ' + label)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


def mesh(label, model, x, y, z, length, width, height, collision=True):
    bounds = model.get_bounds()
    scale = unreal.Vector(length*50/bounds.box_extent.x, width*50/bounds.box_extent.y,
                          height*50/bounds.box_extent.z)
    origin = bounds.origin
    actor = spawn(unreal.StaticMeshActor, label,
                  x-origin.x*scale.x/100, y-origin.y*scale.y/100, z-origin.z*scale.z/100)
    actor.set_actor_scale3d(scale)
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(model)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    if model == cube:
        component.set_material(0, steel)
    return actor


def panel(label, x0, x1, y0, y1, z0, z1):
    return mesh(label,cube,(x0+x1)/2,(y0+y1)/2,(z0+z1)/2,x1-x0,y1-y0,z1-z0)


def sign(label, text, x, y, z, yaw, size=24):
    actor = spawn(unreal.TextRenderActor,label,x,y,z,yaw)
    component = actor.get_component_by_class(unreal.TextRenderComponent)
    component.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    component.set_text(text)
    component.set_world_size(size)
    component.set_text_render_color(unreal.Color(224,236,241,255))


def light(x,y,z):
    lamp = spawn(unreal.PointLight,'ceiling light',x,y,z).get_component_by_class(unreal.PointLightComponent)
    lamp.set_intensity(650)
    lamp.set_attenuation_radius(920)
    lamp.set_cast_shadows(False)


for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)
        continue
    label = actor.get_actor_label()
    if label.startswith('Supply handling and distribution / white-box deck'):
        actor.set_actor_hidden_in_game(True)
        continue
    if not label.startswith(('Upper stair opening guard','Infill stair end enclosure',
                             'Infill stair shaft side','Infill stair bypass wall','Infill stair bypass')):
        continue
    point = actor.get_actor_location()
    scale = actor.get_actor_scale3d()
    side = 1 if point.y > 0 else -1
    if label.startswith('Upper stair opening guard') or (
        label.startswith(('Infill stair end enclosure','Infill stair shaft side','Infill stair bypass wall'))
        and abs(point.z/100-scale.z/2-DECK_8)<.03):
        assert actors.destroy_actor(actor)
    elif label.startswith('Infill stair end enclosure'):
        point.y = side*7790
        actor.set_actor_location(point,False,False)
    else:
        point.y = side*7100
        scale.y = 14.
        actor.set_actor_scale3d(scale)
        actor.set_actor_location(point,False,False)


for side, name in ((-1,'PORT'),(1,'STARBOARD')):
    def part(label, x0,x1,y0,y1,z0,z1):
        a,b=sorted((side*y0,side*y1))
        panel(f'{name} {label}',x0,x1,a,b,z0,z1)

    for number, floor in zip(LEVEL_NUMBERS, LEVELS):
        part('widened landing',629.15,633.02,75.90,78.,floor-.24,floor)
        sign(f'{name} Deck {number} landing direction',f'DECK {number}  /  TURN TO CORRIDOR',
             631.05,side*77.78,floor+2.20,-side*90)
        light(632.2,side*75.1,floor+2.83)

    middle=(DECK_8+DECK_7)/2
    part('lower entry',624.22,629.20,64.,66.,DECK_8-.24,DECK_8)
    part('switchback landing',624.22,633.05,76.,80.,middle-.26,middle)
    part('upper landing',624.22,633.10,61.,66.04,DECK_7-.24,DECK_7)
    part('shaft inboard wall',624.14,624.30,65.9,80.05,DECK_8,DECK_7+3.6)
    part('shaft outboard wall',635.84,636.,64.,80.05,DECK_8,DECK_7+3.6)
    part('shaft end wall',624.14,636.,79.9,80.06,DECK_8,DECK_7+3.6)
    part('shaft roof',624.14,636.,64.,80.06,DECK_7+3.6,DECK_7+3.82)
    part('switchback divider',628.68,628.84,66.02,76.,DECK_8,middle+1.14)
    part('lower landing guard',629.15,633.02,77.88,78.04,DECK_8,DECK_8+1.10)
    part('flight edge wall',632.93,633.09,66.,74.,DECK_8,middle+1.15)
    part('Deck 8 stair transfer header',632.93,633.09,74.,76.,DECK_8+2.5,middle+1.15)
    for lane, bottom, top, reverse in ((631.1,DECK_8,middle,False),(626.4,middle,DECK_7,True)):
        count=ceil((top-bottom)/.175)
        run=10./count
        for i in range(count):
            distance=(i+.5)*run
            y=76.-distance if reverse else 66.+distance
            z=bottom+(top-bottom)*(i+1)/count
            mesh(f'{name} Fenris tread',step,lane,side*y,z-.06,3.55,run,.12,False)
            mesh(f'{name} stair collision',cube,lane,side*y,z-.09,3.55,run,.18).set_actor_hidden_in_game(True)

    part('approach corridor floor',624.22,632.75,7.6,61.,37.76,38.)
    part('approach corridor ceiling',624.22,632.75,7.6,64.,41.6,41.82)
    part('approach inboard wall',624.14,624.30,7.5,66.,38.,41.60)
    part('approach outboard wall',632.61,632.77,7.5,64.,38.,41.60)
    for y in (12.,24.,36.,48.,60.,77.):
        light(628.3,side*y,41.30 if y<70 else middle+2.8)
    sign(f'{name} stair destination','DECK 7  /  TRAINING AND SUPPLY',631.05,side*65.5,30.95,-side*90)
    sign(f'{name} Deck 8 corridor direction','DECK 7 STAIRS',635.72,side*55.,30.76,180,28)
    sign(f'{name} switchback direction','DECK 7  /  CONTINUE UP',628.3,side*79.78,middle+2.05,-side*90)
    sign(f'{name} Deck 7 landing','DECK 7',628.4,side*63.5,40.9,-side*90,43)
    sign(f'{name} return destination','DECK 8  /  RECREATION',628.4,side*60.5,40.46,side*90)

    for title,x0,x1 in (('CREW TRAINING',602.,622.),('SUPPLY DISTRIBUTION',635.,655.)):
        part(title+' floor',x0,x1,7.6,25.5,37.76,38.)
        part(title+' ceiling',x0,x1,7.6,25.5,41.6,41.82)
        part(title+' rear wall',x0,x1,25.35,25.53,38.,41.6)
        for x in (x0,x1):
            part(title+' side wall',x-.08,x+.08,7.42,25.5,38.,41.6)
        door=(x0+x1)/2
        for a,b in ((x0,door-1.6),(door+1.6,x1)):
            part(title+' doorway return',a,b,7.42,7.60,38.,41.6)
        part(title+' doorway header',door-1.6,door+1.6,7.42,7.60,40.65,41.6)
        sign(f'{name} {title}',title,door,side*7.34,41.19,-side*90)
        light(door,side*16.,41.25)

panel('main corridor floor',598.,659.,-7.6,7.6,37.76,38.)
panel('main corridor ceiling',598.,659.,-7.6,7.6,41.6,41.82)
for x in (598.,659.):
    panel('main corridor bulkhead',x-.08,x+.08,-7.66,7.66,38.,41.6)
for side in (-1,1):
    for x0,x1 in ((598.,602.),(622.,624.22),(632.75,635.),(655.,659.)):
        a,b=sorted((side*7.42,side*7.60))
        panel('main corridor side closure',x0,x1,a,b,38.,41.6)
for x in (604.,616.,628.,640.,652.):
    light(x,0.,41.25)
sign('main corridor deck number','DECK 7  /  TRAINING AND SUPPLY',598.12,0.,40.85,0,39)
assert levels.save_current_level()
unreal.log('ORION_DECK_7_SAVED')
