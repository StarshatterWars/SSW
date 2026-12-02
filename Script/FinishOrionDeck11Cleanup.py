"""Remove superseded Deck 11 interiors and complete the standard spine kit."""
from math import ceil
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
z = -234.1747139
aft,fore = 12100,57000
cuts = (22000,32900,45000,55000)
crossovers = (-65000,-48000,-32500,-17000,-3900,7300,*cuts)
spine_start,spine_end = -73700,69743
room_shells = 0
finish = 'Orion Deck 11 finished spine'
kit = 'Orion corridor ceiling kit'
scene = actors.get_all_level_actors()
removed = 0

def is_catwalk_glazing(actor):
    label = actor.get_actor_label().lower()
    return isinstance(actor, unreal.StaticMeshActor) and label.endswith((
        'catwalk glass', 'aft walkway glass', 'aft walkway bridge guard'))


catwalk_glazing = {actor.get_path_name() for actor in scene if is_catwalk_glazing(actor)
                   and not actor.get_editor_property('hidden')}
assert catwalk_glazing, 'The live source is missing the mezzanine catwalk glazing'

for actor in scene:
    if is_catwalk_glazing(actor):
        continue
    f = str(actor.get_folder_path())
    label = actor.get_actor_label()
    low = label.lower()
    p = actor.get_actor_location()
    on_deck = z-35 <= p.z < z+395
    back_of_lift = -73800 < p.x < 69743
    if on_deck and isinstance(actor, unreal.OrionCorridorPanel):
        if label == 'Relocated cabin entry panel':
            room_code = str(actor.get_editor_property('door_label')).split()[0]
            actor.set_editor_property('door_label',f'{room_code}  OFFICER CABIN')
        elif label == 'Officers mess entry panel':
            actor.set_editor_property('door_label',"11-P-OM01  OFFICERS' MESS")
    retired = f == finish or (
        f == kit and (actor.get_editor_property('hidden') or (back_of_lift and on_deck)))
    if isinstance(actor,unreal.OrionOfficerQuarters) and on_deck and (
            f == 'Orion Deck 11 room prefabs'
            or (f == 'Orion Deck 11 connector quarters' and p.x < 0)
            or label == 'Deck 11 relocated officers mess'):
        tags = list(actor.tags)
        if unreal.Name('OrionUnfurnished') not in tags:
            actor.tags = tags+[unreal.Name('OrionUnfurnished')]
        actor.set_editor_property('furnishings',[])
        actor.set_editor_property('interior_doors',[])
        actor.set_editor_property('has_monitor',False)
        actor.rebuild_furnishings()
        room_shells += 1
    if f == 'Orion live Deck 11 crossovers':
        retired |= label == 'Corridor ceiling'
        matched = any(abs(p.x-x)<10 for x in crossovers)
        if matched and abs(p.y)>280:
            retired |= label in ('Junction ceiling','Side corridor connector ceiling','Wayfinder backing')
            retired |= isinstance(actor,unreal.TextRenderActor) and 'DECK 11' in low.upper()
    if f == 'Orion Deck 11 straight entrance':
        retired |= label == 'Continuous deckhead'
    if -46000 < p.x < -40800 and -3500<p.y<-400 and on_deck:
        retired |= f == 'Orion accommodation infill' and any(
            word in low for word in ('dispenser','serving counter','furnishing'))
    retired |= 'access stair central' in low and actor.get_editor_property('hidden')
    retired |= back_of_lift and on_deck and f.startswith((
        'Orion officer accommodation wings/Deck 11/',
        'Orion officer accommodation wings/Furnishings/Deck 11 /',
        'Orion enlisted berthing/Deck 11/',
        'Orion enlisted berthing/Deck 11 officers mess cross passage',
        'Orion forward deck reservations/Deck 11',
    ))
    if on_deck and 34000 < p.x < 66519 and abs(p.y)>390:
        retired |= f in ('Orion officer cabin refit','Orion interactive officer doors',
            'Orion interactive beds','Orion berth maps and Ops seats','Orion officer berth plates',
            'Orion berth markings','Orion accommodation position indicators','Orion accommodation infill',
            'Orion reusable communal heads','Orion crew head stall doors')
        retired |= f.startswith('Orion officer bedrooms/')
        retired |= (f == 'Orion accommodations'
                    and not any(word in low for word in ('stair','landing','lift')))
    if actor.get_editor_property('hidden') and back_of_lift and on_deck:
        retired |= f in ('Orion Deck 11 connector quarters','Orion vertical bridge lift',
                         'Orion accommodations','Orion accommodation infill')
        retired |= f == 'None' and low.startswith(('ready room review / crew','ready room review / aft',
                                                     'forward windows / sealed envelope'))
    if on_deck and abs(p.y)<360 and aft <= p.x <= fore:
        retired |= low.startswith(('deck 11 bridge lift connector','deck 11 connector port wall',
                        'deck 11 connector starboard wall','deck 11 connector wall between officer doors',
                        'deck 11 connector wall beyond officer doors','sealed former officer berth entrance'))
        retired |= f in ('Orion officer berth plates','Orion berth markings')
        retired |= f in ('Orion corridor center lighting','Orion corridor floor lighting') and (
            isinstance(actor,unreal.PointLight) or isinstance(actor,unreal.StaticMeshActor))
    if on_deck and f == 'Orion live Deck 11 crossovers fitted portals':
        retired |= low.startswith(('local medbay side wall','officer cabin wing outer bulkhead'))
    if retired:
        assert actors.destroy_actor(actor)
        removed += 1

cube = unreal.load_asset('/Engine/BasicShapes/Cube')
matte = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
deck = unreal.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
red = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandRed')
assert cube and matte and deck and red

def spawn(cls,label,position,folder=finish):
    actor=actors.spawn_actor_from_class(cls,unreal.Vector(*position))
    assert actor, label
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    return actor

def block(label,a,b,c,d,e,f,material,walk=True):
    actor=spawn(unreal.StaticMeshActor,label,((a+b)/2,(c+d)/2,(e+f)/2))
    actor.set_actor_scale3d(unreal.Vector((b-a)/100,(d-c)/100,(f-e)/100))
    component=actor.static_mesh_component
    component.set_static_mesh(cube)
    component.set_material(0,material)
    component.set_collision_profile_name('BlockAll' if walk else 'NoCollision')

floor_end = fore
for actor in scene:
    if actor.get_actor_label() == 'Orion_D11_ForwardSpine_Floor':
        center, extent = actor.get_actor_bounds(False)
        floor_end = min(floor_end, center.x-extent.x)
for a in range(aft,int(floor_end),1200):
    block('Deck 11 continuous floor',a,min(a+1200,floor_end),-300,300,z-24,z,deck)
for side in (-1,1):
    c,d = sorted((side*300,side*316))
    stripe0,stripe1 = sorted((side*298,side*300))
    for a,b in zip((aft,*(x+240 for x in cuts)),(*(x-240 for x in cuts),fore)):
        block('Deck 11 matte wall',a,b,c,d,z,z+350,matte)
        block('Deck 11 continuous stripe',a,b,stripe0,stripe1,z+98,z+106,red,False)
    for x in cuts:
        block('Deck 11 crossover header',x-240,x+240,c,d,z+265,z+350,matte)

base='/Game/ThirdPerson/OrionWayfinding/Circulation/BP_OrionCorridorCeiling'
classes=[]
for name in (base,base+'_Junction'):
    cls = unreal.load_class(None,name+'.'+name.rsplit('/',1)[1]+'_C')
    assert cls,name
    classes.append(cls)

count=ceil((spine_end-spine_start)/300)
pitch=(spine_end-spine_start)/count
for index in range(count):
    x=spine_start+(index+.5)*pitch
    module=spawn(classes[int(any(abs(x-c)<pitch/2 for c in crossovers))],
        'Deck 11 spine ceiling module',(x,0,z+350),kit)
    module.set_actor_scale3d(unreal.Vector(pitch/300,1,1))
    if aft<=x<=fore:
        light=spawn(unreal.PointLight,'Deck 11 ceiling fixture',(x,0,z+272))
        component=light.get_component_by_class(unreal.PointLightComponent)
        component.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
        component.set_intensity(500)
        component.set_attenuation_radius(650)
        component.set_cast_shadows(False)

charcoal=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')

def frame_text(number, code, location, yaw):
    identifier=f'D11-F{number:02d}-{code}'
    label=spawn(unreal.TextRenderActor,identifier,location)
    label.set_actor_rotation(unreal.Rotator(yaw=yaw),False)
    text=label.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(identifier)
    text.set_world_size(15)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)

for number,x in enumerate(reversed(crossovers),1):
    # Center signs face both directions of travel along the spine.
    block('Center frame sign housing',x-5,x+5,-155,155,z+230,z+275,charcoal,False)
    frame_text(number,'C',(x-7,0,z+252),180)
    frame_text(number,'C',(x+7,0,z+252),0)
    for side in (-1,1):
        for index in range(5):
            module=spawn(classes[0],'Deck 11 transverse ceiling module',
                         (x,side*(450+index*300),z+350),kit)
            module.set_actor_rotation(unreal.Rotator(yaw=90),False)
            # Cover the full connector envelope, including the two wall caps.
            module.set_actor_scale3d(unreal.Vector(1,512/600,1))
        y0,y1=sorted((side*285,side*295))
        # The lowest junction pipe starts at 302.5 cm above the deck.
        block('Crossover wayfinder housing',x-155,x+155,y0,y1,z+230,z+275,charcoal,False)
        frame_text(number,'P' if side<0 else 'S',(x,side*283,z+252),-side*90)

assert room_shells == 21,room_shells
retained_glazing = {actor.get_path_name() for actor in actors.get_all_level_actors()
                    if is_catwalk_glazing(actor) and not actor.get_editor_property('hidden')}
assert retained_glazing == catwalk_glazing, 'Deck cleanup changed the mezzanine catwalk glazing'
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_DECK11_FINISH_BAKED removed={removed} spine_modules={count} transverse_modules={len(crossovers)*10} empty_rooms={room_shells} catwalk_glass={len(retained_glazing)}')
