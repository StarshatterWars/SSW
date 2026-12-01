"""Fit the dorsal hull and walkable stair core in a separate Orion review map."""
import json
from math import atan, ceil, degrees, hypot
from pathlib import Path

import unreal

BASE = '/Game/ThirdPerson/Maps/OrionForwardDeckReview'
MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
DEST = '/Game/Models/Orion/Windows'
HULL = 'SM_OrionHullThreeLevelBridge'
FOLDER = 'Orion central core'
SOURCE = Path(unreal.Paths.project_dir()) / 'ArtSource/Assets/Orion/Windows'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
if assets.does_asset_exist(MAP):
    assert levels.load_level(MAP)
    for actor in actors.get_all_level_actors():
        if str(actor.get_folder_path()) == FOLDER:
            assert actors.destroy_actor(actor)
else:
    assert levels.new_level_from_template(MAP, BASE)

cube = assets.load_asset('/Engine/BasicShapes/Cube')
steel = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
glass = assets.load_asset('/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass')
assert cube and steel and glass


def vec(x, y, z):
    return unreal.Vector(x*100, y*100, z*100)


def spawn(cls, label, x, y, z, rotation=None):
    actor = actors.spawn_actor_from_class(cls, vec(x,y,z), rotation or unreal.Rotator())
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


def box(label, a, b, c, d, low, high, material=steel, roll=0, yaw=0):
    assert a<b and c<d and low<high, label
    actor = spawn(unreal.StaticMeshActor, label, (a+b)/2, (c+d)/2, (low+high)/2,
                  unreal.Rotator(roll=roll, yaw=yaw))
    actor.set_actor_scale3d(unreal.Vector(b-a, d-c, high-low))
    mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(cube)
    mesh.set_material(0, material)
    mesh.set_collision_profile_name('BlockAll')
    return actor


def deck(label, a, b, c, d, z):
    box(label, a,b,c,d,z-.22,z)


def light(x,y,z,label='Core overhead light'):
    actor = spawn(unreal.PointLight, label, x,y,z)
    component = actor.get_component_by_class(unreal.PointLightComponent)
    component.set_intensity(530)
    component.set_attenuation_radius(1450)
    component.set_cast_shadows(False)


def sign(label,x,y,z):
    actor = spawn(unreal.TextRenderActor, label, x,y,z, unreal.Rotator(yaw=0))
    text = actor.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(label)
    text.set_world_size(32)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)


def fit_hull():
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / 'OrionHullThreeLevelBridge.fbx')
    task.destination_path = DEST
    task.destination_name = HULL
    task.automated = True
    task.replace_existing = True
    options = unreal.FbxImportUI()
    options.import_materials = False
    options.import_textures = False
    options.static_mesh_import_data.set_editor_property('auto_generate_collision', False)
    options.static_mesh_import_data.set_editor_property('generate_lightmap_u_vs', False)
    task.options = options
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = assets.load_asset(f'{DEST}/{HULL}')
    assert mesh
    actor, = [a for a in actors.get_all_level_actors() if a.get_actor_label().startswith('Orion hull with ')]
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    old = component.get_editor_property('static_mesh').get_bounds()
    assert (old.box_extent-mesh.get_bounds().box_extent).length() < 5
    finish = assets.load_asset(f'{DEST}/M_OrionHullAztecPBR')
    assert finish
    for index in range(3):
        mesh.set_material(index, component.get_material(index))
    mesh.set_material(0, finish)
    component.set_static_mesh(mesh)
    component.set_material(0, finish)
    assert assets.save_loaded_asset(mesh)
    actor.set_actor_label('Orion hull with dorsal and forward windows')


def fenris_tread(riser, forward):
    path = ('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/'
            'Fenris_Corridor_StairStep_01_001')
    mesh = assets.load_asset(path)
    assert mesh
    bounds = mesh.get_bounds()
    center, extent = riser.get_actor_bounds(False)
    scale = unreal.Vector(extent.y / bounds.box_extent.x, extent.x / bounds.box_extent.y,
                          6.0 / bounds.box_extent.z)
    sign = 1 if forward else -1
    center += unreal.Vector(sign * bounds.origin.y * scale.y, -sign * bounds.origin.x * scale.x,
                            extent.z - 5.5 - bounds.origin.z * scale.z)
    tread = spawn(unreal.StaticMeshActor, 'Central core Fenris tread', center.x / 100,
                  center.y / 100, center.z / 100, unreal.Rotator(yaw=sign * 90))
    tread.set_actor_scale3d(scale)
    component = tread.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(mesh)
    component.set_collision_profile_name('NoCollision')


def fit_deck10_observation():
    panes = json.loads((SOURCE / 'observation_windows.json').read_text(encoding='utf-8'))
    assert len(panes) == 8
    for actor in actors.get_all_level_actors():
        label = actor.get_actor_label()
        if label.startswith('Deck 10 observation '):
            assert actors.destroy_actor(actor)
            continue
        if not label.startswith('Orion window decks / ') or 'DECK 2  OBSERVATION' not in label:
            continue
        if 'outboard backing' in label or 'future glazing bay' in label:
            assert actors.destroy_actor(actor)
        elif isinstance(actor, unreal.TextRenderActor):
            location = actor.get_actor_location()
            location.y = 21200 if location.y > 0 else -21200
            location.z = 510
            actor.set_actor_location(location, False, False)
    for side in (-1, 1):
        def return_panel(name, a, b, near, far, low, high):
            c, d = sorted((side*near, side*far))
            box('Deck 10 observation ' + name, a, b, c, d, low, high)

        return_panel('floor extension', 632.,669.,203.95,213.95,1.60,1.858252861)
        return_panel('ceiling extension', 632.,669.,203.95,212.35,5.58,5.78)
        for x in (632.,669.):
            return_panel('end return', x-.12,x+.12,203.88,212.32,1.60,5.78)
        for a,b in ((631.88,633.76),(667.24,669.12)):
            return_panel('side jamb', a,b,211.85,212.35,1.82,5.68)
        return_panel('sill', 633.70,667.30,212.28,213.64,1.82,2.57)
        return_panel('head', 633.70,667.30,212.15,212.38,4.82,5.69)
        for x in (639.,651.,663.):
            light(x, side*208.5, 5.20, 'Deck 10 observation overhead light')
    for pane in panes:
        x,y,z = pane['x'],pane['interiorY'],(pane['low']+pane['high'])/2
        slope = pane['slopeYPerZ']
        width = pane['width']/2 + .012
        height = (pane['high']-pane['low'])/2*hypot(1,slope) + .012
        box('Deck 10 observation glazing',x-width,x+width,y-.025,y+.025,z-height,z+height,
            glass,roll=degrees(atan(slope)))


def open_observation_stair_exit():
    # Preserve the partition between the hall and stair shaft. Stop it
    # short of the last flight so the 194 m lane opens into the rec deck.
    for side, name in ((-1, 'Port'), (1, 'Starboard')):
        partition, = [
            actor for actor in actors.get_all_level_actors()
            if actor.get_actor_label().startswith(f'Forward windows / {name} Deck 1 room partition')
            and abs(actor.get_actor_location().x-62400) < 2
        ]
        location = partition.get_actor_location()
        scale = partition.get_actor_scale3d()
        location.y = side * (179. + 192.55) * 50
        scale.y = 192.55 - 179.
        partition.set_actor_scale3d(scale)
        partition.set_actor_location(location, False, False)


def stairwell(x, levels, flights, name):
    x0, x1 = x-5.3, x+5.3
    deck(name+' foundation', x0-1.7,x1+3,-2.9,2.9,levels[0])
    for bottom, top, count in zip(levels, levels[1:], flights):
        rise = (top-bottom)/count
        for flight in range(count):
            forward = flight%2 == 1
            lane = 1.45 if forward else -1.45
            base = bottom+flight*rise
            steps = ceil(rise/.18)
            for step in range(steps):
                index = step if forward else steps-1-step
                a = x0+index*(x1-x0)/steps
                b = x0+(index+1)*(x1-x0)/steps
                finish = base+(step+1)*rise/steps
                riser = box(name+' stair tread', a,b,lane-1.38,lane+1.38,base-.12,finish)
                if name == 'Central core':
                    fenris_tread(riser, forward)
            a,b = (x1,x1+2.9) if forward else (x0-1.7,x0)
            deck(name+' landing', a,b,-2.88,2.88,base+rise)
            if forward and (flight+1 < count or (name == 'Central core' and top < levels[-1])):
                box(name+' turn landing guard',b-.08,b,-2.88,2.88,base+rise,base+rise+1.1)
            if name == 'Central core' and forward:
                for side in (-1, 1):
                    edge = side * 2.88
                    box(name+' landing side guard',a,b,edge-.06,edge+.06,base+rise,base+rise+1.1)
            light((a+b)/2,0,base+rise+2.55)
        sign(f'{name.upper()}  {top:g} M',x1+2.6,0,top+2.45)
    box(name+' center partition',x0,x1,-.065,.065,levels[0]-.13,levels[-1]+2.8)
    for edge in (-1,1):
        y = edge*2.9
        box(name+' shaft side',x0-1.7,x1,y-.07,y+.07,levels[0]-.13,levels[-1]+2.8)
    box(name+' shaft end',x0-1.8,x0-1.65,-2.95,2.95,levels[0]-.13,levels[-1]+2.8)


fit_hull()
fit_deck10_observation()
open_observation_stair_exit()
panes = json.loads((SOURCE / 'dorsal_windows.json').read_text(encoding='utf-8'))
bridge = json.loads((SOURCE / 'forward_bridge_windows.json').read_text(encoding='utf-8'))
supplemental = json.loads((SOURCE / 'supplemental_windows.json').read_text(encoding='utf-8'))
for label, windows in (('Dorsal glazing',panes),('Forward bridge glazing',bridge),
                       ('Supplemental hull glazing',supplemental)):
    for pane in windows:
        x,y,z = pane['x'],pane['interiorY'],(pane['low']+pane['high'])/2
        sx,sz = pane.get('slopeYPerX',0.),pane['slopeYPerZ']
        w = pane['width']/2*hypot(1,sx)
        h = (pane['high']-pane['low'])/2*hypot(1,sz)
        box(label, x-w-.012,x+w+.012,y-.025,y+.025,z-h-.012,z+h+.012,glass,
            roll=degrees(atan(sz)), yaw=degrees(atan(sx)))

floor = 165.60
fleet_deck = 144.10


def command_gallery(z):
    near, far, edge = 23., 74., 24.
    for a,b,c,d in ((14.,near,-34.2,34.2),(far,82.95,-34.2,34.2),
                    (near,far,-34.2,-edge),(near,far,edge,34.2)):
        deck('Command gallery perimeter',a,b,c,d,z)
    for a,b,c,d in ((near-.09,near+.09,-edge,edge),(far-.09,far+.09,-edge,edge),
                    (near,far,-edge-.09,-edge+.09),(near,far,edge-.09,edge+.09)):
        box('Command gallery overlook guard',a,b,c,d,z,z+1.25)


stairwell(-385., (109.,126.,146.,floor), (4,4,4), 'Central core')
# The upper corridor approaches both ends of the shaft. Close the unused
# half at the east landing and the entire blind opening at the west end.
box('Central core Deck 3 west shaft guard', -391.08,-390.92,-2.91,2.91,floor-.22,floor+1.25)
box('Central core Deck 3 east shaft guard', -379.70,-379.54,-2.91,-.06,floor-.22,floor+1.25)
stairwell(-681., (floor,181.,197.,204.5), (4,4,2), 'Aft observatory core')
stairwell(90., (fleet_deck,floor,173.6), (6,2), 'Forward bridge core')
for a,b in ((-672.7,-391.),(-376.8,14.),(98.2,132.)):
    deck('Dorsal center aisle',a,b,-3.0,3.0,floor)
for side in (-1,1):
    c,d = sorted((side*2.87,side*8))
    for a,b in ((-673.,14.),(82.95,132.)):
        deck('Dorsal bypass aisle',a,b,c,d,floor)
    for a,b in ((-587.,-430.),(-326.,-30.)):
        c,d = sorted((side*8,side*16.34))
        deck('Window gallery floor',a,b,c,d,floor)
        for x in (a,b):
            box('Window gallery end bulkhead',x-.08,x+.08,c,d,floor,170.25)
        c,d = sorted((side*16.17,side*16.32))
        box('Window sill and backing',a,b,c,d,floor-.17,166.82)
        box('Window head',a,b,c,d,169.08,170.25)
    for a,b in ((-673.,-587.),(-430.,-326.),(-30.,14.),(104.,132.)):
        y=side*8
        box('Dorsal corridor enclosure',a,b,y-.09,y+.09,floor-.21,170.3)
    for x in range(-666,132,20):
        light(x,side*5,169.75)
    c,d=sorted((side*3,side*8))
    for z in (197.,204.5):
        deck('Observatory landing bypass',-709.,-672.8,c,d,z)
        deck('Observatory crossover',-716.,-709.,-8.,8.,z)
    c,d=sorted((side*8.,side*29.))
    deck('Aft command support',-716.,-686.,c,d,197.)
    deck('Aft observatory and lounge',-716.,-686.,c,d,204.5)
    for z in (197.,204.5):
        light(-700.,side*14.,z+2.65)
box('Dorsal corridor end bulkhead',131.91,132.09,-8.,8.,floor,170.3)
for a,b in ((-673.,14.),(104.,132.)):
    box('Dorsal corridor ceiling',a,b,-8.,8.,170.15,170.35)
for z, name in ((fleet_deck,'Fleet operations'),(floor,'Main bridge'),(173.6,'Command gallery')):
    side_edge = 34.20 if z != floor else 39.15
    if name == 'Command gallery':
        command_gallery(z)
    else:
        deck(name+' deck',-5. if z == fleet_deck else 14.,82.95,-side_edge,side_edge,z)
    deck(name+' stair access',82.95,101.,2.9,8.,z)
    if z == fleet_deck:
        for side in (-1,1):
            c,d=sorted((side*8,side*34.2))
            deck('Fleet operations side gallery',82.95,106.,c,d,z)
            c,d=sorted((side*8,side*25.))
            deck('Fleet operations tapered gallery',106.,120.5,c,d,z)
        box('Fleet operations clerestory ceiling',-5.,82.95,-34.2,34.2,156.6,156.82)
    if name == 'Command gallery':
        box('Command gallery ceiling',14.,82.95,-34.2,34.2,179.5,179.72)
    for y in (-side_edge,side_edge):
        box(name+' window sill',14.,82.95,y-.075,y+.075,z,z+1.16)
    for x in (24.,48.,72.):
        for y in ((-28.,28.) if name == 'Command gallery' else (-18.,18.)):
            light(x,y,z+3.)
    sign(name.upper(),81.,0,z+2.65)
for z in (109.,126.,146.):
    deck('Central-core deck landing',-379.7,-367.5,-4.4,4.4,z)
    light(-373.,0,z+2.75)
sign('AFT  /  STELLAR OBSERVATORY',-660.,0,floor+2.6)
sign('COMMAND OFFICES  /  BRIEFING  /  WATCH STATION',-701.,0,199.65)
sign('STELLAR OBSERVATORY  /  OBSERVATION LOUNGE',-701.,0,207.1)
sign('FORWARD  /  THREE-LEVEL BRIDGE',4.,0,floor+2.6)
sign('DECK 3  /  CENTRAL CORE',-370.,0,floor+2.6)
start, = [a for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart)]
start.set_actor_location(vec(-361.,0,floor+1.05),False,False)
start.set_actor_rotation(unreal.Rotator(yaw=180),False)
assert levels.save_current_level()
unreal.log(f'ORION_CENTRAL_CORE saved {len(bridge)} bridge panes and {len(supplemental)} supplemental panes')
