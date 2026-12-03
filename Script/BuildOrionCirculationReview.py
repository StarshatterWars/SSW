"""Build the Orion circulation blockout in a separate, editable Unreal level."""
from math import ceil, floor as floor_index
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from OrionForwardDeckLayout import ZONES
from OrionCorridorInstances import instance
from OrionDeckPalette import COLOR_NAMES, PALETTE

MAP = '/Game/ThirdPerson/Maps/OrionCirculationReview'
SOURCE = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion circulation blockout'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)

assert levels.load_level(SOURCE)
hull, = [a for a in actors.get_all_level_actors()
         if isinstance(a, unreal.StaticMeshActor)
         and a.get_actor_label().startswith('Orion hull with ')]
hull_transform = hull.get_actor_transform()
hull_mesh = hull.static_mesh_component.static_mesh
floor = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
wall = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
cube = assets.load_asset('/Engine/BasicShapes/Cube')
step = assets.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/Fenris_Corridor_StairStep_01_001')
assert all((floor, wall, cube, step))

if assets.does_asset_exist(MAP):
    assert levels.load_level(MAP)
    for actor in actors.get_all_level_actors():
        if str(actor.get_folder_path()).startswith(FOLDER):
            assert actors.destroy_actor(actor)
else:
    assert levels.new_level(MAP)

COLOR_PATH = '/Game/ThirdPerson/OrionWayfinding/Circulation'
factory = unreal.AssetToolsHelpers.get_asset_tools()
editing = unreal.MaterialEditingLibrary
bands = []
for name, color in zip(COLOR_NAMES, PALETTE):
    asset_name = 'M_OrionDeckBand' + name
    path = f'{COLOR_PATH}/{asset_name}'
    material = assets.load_asset(path) if assets.does_asset_exist(path) else None
    if not material:
        material = factory.create_asset(asset_name,COLOR_PATH,unreal.Material,unreal.MaterialFactoryNew())
        material.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
        expression = editing.create_material_expression(material,unreal.MaterialExpressionConstant3Vector,-250,0)
        assert editing.connect_material_property(expression,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    else:
        expression = editing.get_material_property_input_node(material, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    assert isinstance(expression, unreal.MaterialExpressionConstant3Vector), material.get_name()
    expression.set_editor_property('constant',unreal.LinearColor(
        *(0.75*(channel/255)**2.2 for channel in color),1.0))
    editing.recompile_material(material)
    assert assets.save_loaded_asset(material,False)
    bands.append(material)

TILE_METERS = 1.0
PANEL_TILES = 16
DECK_11 = -2.341747139
DECKS = {11: DECK_11}
for number, _, bounds, _ in ZONES:
    if number is not None:
        DECKS.setdefault(number, bounds[4])

def vector(x, y, z):
    return unreal.Vector(x*100, y*100, z*100)

def spawn(cls, label, center, folder, yaw=0):
    actor = actors.spawn_actor_from_class(cls, vector(*center), unreal.Rotator(yaw=yaw))
    assert actor, label
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(f'{FOLDER}/{folder}'))
    return actor

ceiling_faces = []


def box(label, bounds, material, folder, collision=True):
    a,b,c,d,lo,hi = bounds
    assert a < b and c < d and lo < hi, (label, bounds)
    if label in ('Corridor ceiling', 'Junction ceiling', 'Cross passage ceiling', 'Engineering overhead'):
        for x0,x1,y0,y1,z0,other in ceiling_faces:
            overlaps = min(b,x1)-max(a,x0) > .001 and min(d,y1)-max(c,y0) > .001
            assert not (abs(z0-lo) < .001 and overlaps), (label, folder, other)
        ceiling_faces.append((a,b,c,d,lo,folder))

    actor = spawn(unreal.StaticMeshActor, label, ((a+b)/2,(c+d)/2,(lo+hi)/2), folder)
    actor.set_actor_scale3d(unreal.Vector(b-a,d-c,hi-lo))
    comp = actor.static_mesh_component
    comp.set_static_mesh(cube)
    comp.set_material(0, material)
    comp.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    return actor

def deck(label, x0, x1, y0, y1, z, folder):
    # Short panels keep the physics shapes within a practical aspect ratio.
    def cuts(start, end):
        # Snap long slab seams to shared tile coordinates. Keep a fitted edge
        # where a stair tread, opening, or hull boundary cuts through a tile.
        interval = PANEL_TILES * TILE_METERS
        first = floor_index(start / interval) + 1
        return [start, *(i * interval for i in range(first, ceil(end / interval))), end]

    xs, ys = cuts(x0,x1), cuts(y0,y1)
    for a,b in zip(xs,xs[1:]):
        for c,d in zip(ys,ys[1:]):
            box(label, (a,b,c,d,z-.18,z), floor, folder)

def sign(deck_number, title, x, y, z, side, folder, large=False):
    width, height = (2.8,.63) if large else (.68,.62)
    yaw = -side*90
    box('Wayfinder backing' if large else 'Deck display housing',
        (x-width/2,x+width/2,y-.045,y+.045,z-height/2,z+height/2), wall, folder, False)
    actor = spawn(unreal.TextRenderActor, f'Deck {deck_number:02d} {title}',
                  (x,y-side*.052,z), folder, yaw)
    text = actor.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(f'DECK {deck_number:02d}  /  {title}' if large else f'DECK\n{deck_number:02d}')
    text.set_text_render_color(unreal.Color(*PALETTE[(deck_number-1)//2],255))
    text.set_world_size(20 if large else 18)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)

ceiling_fixture = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
assert ceiling_fixture

def corridor_fixture(x, y, ceiling_z, folder):
    box('Ceiling fixture housing',(x-.46,x+.46,y-.16,y+.16,
        ceiling_z-.10,ceiling_z),ceiling_fixture,folder,False)
    light = spawn(unreal.PointLight,'Ceiling fixture light',(x,y,ceiling_z-.78),folder)
    component = light.get_component_by_class(unreal.PointLightComponent)
    component.set_editor_property('intensity_units',unreal.LightUnits.CANDELAS)
    component.set_intensity(92)
    component.set_attenuation_radius(650)
    component.set_cast_shadows(False)

def passage(number, x0, x1, y, junctions, folder, headroom=3.5, elevation=None):
    z = DECKS[number] if elevation is None else elevation
    deck('Six-tile clear walking surface',x0,x1,y-3,y+3,z,folder)
    box('Corridor ceiling',(x0,x1,y-3.16,y+3.16,z+headroom,z+headroom+.16),wall,folder,False)
    openings = [(x-2.4,x+2.4) for x,_ in junctions]
    spans = list(zip([x0]+[b for _,b in openings], [a for a,_ in openings]+[x1]))
    for side in (-1,1):
        edge = y+side*3.08
        stripe_y = edge-side*.088
        for a,b in spans:
            box('Deck color band',(a,b,stripe_y-.009,stripe_y+.009,
                z+.98,z+1.06),bands[(number-1)//2],folder,False)
            box('Matte corridor wall',(a,b,edge-.08,edge+.08,z,z+headroom),wall,folder)
            for index in range(ceil((b-a)/30)):
                sign(number,'',a+(index+.5)*(b-a)/ceil((b-a)/30),edge-side*.10,z+2.25,side,folder)
        for x,title in junctions:
            box('Bulkhead opening header',(x-2.4,x+2.4,edge-.08,edge+.08,z+2.65,z+headroom),wall,folder)
            sign(number,title,x,edge-side*.10,z+3.02,side,folder,True)
            return_start, return_end = sorted((y+side*3, y+side*3.64))
            for jamb in (-1,1):
                opening_face = x+jamb*2.4
                outside_face = opening_face+jamb*.16
                wall_x0,wall_x1 = sorted((opening_face,outside_face))
                corner = box('Junction corner return',(wall_x0,wall_x1,return_start,return_end,
                    z,z+headroom),wall,folder)
                sign_y = y+side*3.32
                sign_x0,sign_x1 = sorted((opening_face,opening_face-jamb*.025))
                housing = box('Corner sign housing',(sign_x0,sign_x1,sign_y-.25,sign_y+.25,
                    z+1.49,z+1.72),wall,folder,False)
                side_name = 'PORT' if side < 0 else 'STBD'
                label = spawn(unreal.TextRenderActor, 'Junction corner deck sign',
                    (opening_face-jamb*.031,sign_y,z+1.605),folder,180 if jamb > 0 else 0)
                text = label.get_component_by_class(unreal.TextRenderComponent)
                text.set_text(f'{number:02d} / {side_name}')
                text.set_world_size(9)
                text.set_text_render_color(unreal.Color(235,239,245,255))
                text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
                text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
                band_x0,band_x1 = sorted((opening_face,opening_face-jamb*.018))
                band_y0,band_y1 = sorted((stripe_y, y+side*3.64))
                stripe = box('Junction corner color band',(band_x0,band_x1,band_y0,band_y1,
                    z+.98,z+1.06),bands[(number-1)//2],folder,False)
                hand = 'Fore' if jamb > 0 else 'Aft'
                instance(f'BP_OrionJunctionCorner_{side_name}_{hand}',
                    f'Deck {number:02d} {side_name} {hand} junction corner',
                    vector(opening_face, y+side*3, z),
                    {'CornerPanel':corner,'SignHousing':housing,'SignText':label,'Stripe':stripe})
            lo,hi=sorted((y+side*3,y+side*8.8))
            deck('Recessed junction landing',x-2.4,x+2.4,lo,hi,z,folder)
            y0,y1 = sorted((y+side*3.16,y+side*8.8))
            box('Junction ceiling',(x-2.56,x+2.56,y0,y1,z+headroom,z+headroom+.16),wall,folder,False)
            is_connected = ('CROSS PASSAGE' in title or 'LIFTS' in title or title == 'AFT CREW BERTHS' or 'TRANSVERSE' in title
                            or (number in (10,11,12) and x in (345,466,520)))
            if not is_connected:
                end = y+side*8.72
                box('Temporary landing guard',(x-2.4,x+2.4,end-.06,end+.06,z,z+1.1),wall,folder)
            for offset in (1.25,4.65):
                corridor_fixture(x,y+side*(3+offset),z+headroom,folder)
    count = ceil((x1-x0)/3)
    spacing = (x1-x0)/count
    for index in range(count):
        corridor_fixture(x0+(index+.5)*spacing,y,z+headroom,folder)


hull_actor = spawn(unreal.StaticMeshActor,'Reference hull with window cutouts',(0,0,0),'Hull reference')
hull_actor.set_actor_transform(hull_transform,False,True)
hull_actor.static_mesh_component.set_static_mesh(hull_mesh)
hull_actor.static_mesh_component.set_collision_profile_name('NoCollision')
# Review spans use the authored hull reservations. Unbuilt rooms remain open stubs.
crossovers = (
    (-650, 'Aft services', ()),
    (-480, 'Aft crew', ('CREW BERTHS','CREW SUPPORT')),
    (-325, 'Aft access', ()),
    (-170, 'Engineering access', ()),
    (-39, 'Midships access', ()),
    (73, 'Bridge lift access', ()),
    (220, 'Forward services', ()),
    (329, 'Midships stairs', ('COMMUNAL HEAD','LOCKER ROOM')),
    (450, 'Mess stairs', ('MEDBAY','MEDICAL STORES')),
    (550, 'Ops access', ()),
)
main = [(-700,'AFT DORSAL LIFTS'),(-480,'AFT CREW BERTHS'),(-265,'AFT COMMUNAL HEADS'),
        (-55,'MIDSHIPS STAIRS'),(57,'BRIDGE LIFTS'),(265,'MEDBAYS'),
        (345,'PAIRED STAIRS'),(466,'MESS HALLS / STAIRS'),(520,'PAIRED STAIRS'),(603,'OPS MEZZANINE')]
main.extend((x, 'TRANSVERSE / '+area.upper()) for x,area,_ in crossovers if x != -480)
main.sort()
passage(11,-737,633,0,main,'Deck 11 / Main crew passage')
# Each transverse route opens into matched port and starboard service corridors.
glass = assets.load_asset('/Game/SciFiInterior02/Materials/M_TintedGlass')
assert glass
z = DECKS[11]
for junction_x, area, room_names in crossovers:
    half_span, room_offset = (30,13) if junction_x == -480 else (10,5.5)
    xmin,xmax = junction_x-half_span,junction_x+half_span
    left_room,right_room = junction_x-room_offset,junction_x+room_offset
    for side, side_name in ((-1,'Port'),(1,'Starboard')):
        folder = f'Deck 11 / {side_name} {area} branch'
        def signed_span(lo, hi):
            return sorted((side*lo,side*hi))

        inner, outer = signed_span(18,24)
        deck('Side corridor deck',xmin,xmax,inner,outer,z,folder)
        box('Side corridor ceiling',(xmin,xmax,inner,outer,z+3.5,z+3.66),wall,folder,False)
        y0,y1 = signed_span(8.8,18)
        deck('Side corridor connector',junction_x-2.4,junction_x+2.4,y0,y1,z,folder)
        box('Side corridor connector ceiling',(junction_x-2.56,junction_x+2.56,y0,y1,z+3.5,z+3.66),wall,folder,False)
        for edge in (junction_x-2.48,junction_x+2.48):
            box('Connector wall',(edge-.08,edge+.08,y0,y1,z,z+3.5),wall,folder)
        y0,y1 = signed_span(17.84,18)
        for start,end in ((xmin,junction_x-2.4),(junction_x+2.4,xmax)):
            box('Side corridor inner wall',(start,end,y0,y1,z,z+3.5),wall,folder)
        for edge in (xmin,xmax):
            box('Side corridor end wall',(edge-.08,edge+.08,inner,outer,z,z+3.5),wall,folder)
        wall_lo,wall_hi = signed_span(24,24.16)
        wall_y = (wall_lo+wall_hi)/2
        spans = ((xmin,left_room-2),(left_room+2,right_room-2),(right_room+2,xmax)) if room_names else ((xmin,xmax),)
        for start,end in spans:
            box('Side corridor outer wall',(start,end,wall_lo,wall_hi,z,z+3.5),wall,folder)
        for x, title in zip((left_room,right_room),room_names):
            pieces = {}
            def part(key, left, right, base, top, material=wall):
                pieces[key] = box(key,(x+left,x+right,wall_lo,wall_hi,z+base,z+top),
                                  material,folder)
            part('LeftJamb',-2,-1.78,0,3.5)
            part('DoorInfill',-1.78,0,0,2.18)
            part('DoorHeader',-1.78,0,2.18,3.5)
            part('WindowSill',0,1.64,0,1.15)
            part('WindowHead',0,1.64,2.12,3.5)
            part('WindowInfill',0,1.64,1.15,2.12)
            glass_lo,glass_hi = signed_span(24.035,24.065)
            pieces['WindowGlass'] = box('Window glass',(x,x+1.64,glass_lo,glass_hi,z+1.15,z+2.12),glass,folder)
            part('RightJamb',1.64,2,0,3.5)
            pic_lo,pic_hi = signed_span(23.90,23.96)
            pieces['Picture'] = box('Picture mount',(x+1.67,x+1.97,pic_lo,pic_hi,z+1.48,z+1.76),wall,folder,False)
            stripe_lo,stripe_hi = signed_span(23.982,24)
            pieces['Stripe'] = box('Wall stripe',(x,x+2,stripe_lo,stripe_hi,z+.98,z+1.06),bands[5],folder,False)
            panel = instance(f'BP_OrionCorridorWall_RoomEntry_{side_name}',f'{side_name} {title} room entry',
                             vector(x,wall_y,z),pieces,show_indicator=False)
            panel.set_editor_property('has_door',True)
            panel.set_editor_property('door_label',title)
            panel.set_editor_property('has_window',True)
            panel.set_editor_property('door_mount',unreal.Transform(location=unreal.Vector(-89,0,105),
                                 rotation=unreal.Rotator(),scale=unreal.Vector(1,1,1)))
            room_lo,room_hi = signed_span(24,34)
            deck('Room blockout floor',x-4,x+4,room_lo,room_hi,z,folder)
            box('Room blockout ceiling',(x-4,x+4,room_lo,room_hi,z+3.5,z+3.66),wall,folder,False)
            for edge in (x-4,x+4):
                box('Room side wall',(edge-.08,edge+.08,room_lo,room_hi,z,z+3.5),wall,folder)
            end_lo,end_hi = signed_span(34,34.16)
            box('Room end wall',(x-4,x+4,end_lo,end_hi,z,z+3.5),wall,folder)
            corridor_fixture(x,side*29,z+3.5,folder)
        fixture_count = ceil((xmax-xmin)/3)
        spacing = (xmax-xmin)/fixture_count
        for index in range(fixture_count):
            corridor_fixture(xmin+(index+.5)*spacing,side*21,z+3.5,folder)

for number,x0,x1 in ((1,18,78),(2,18,132),(3,-5,83),(4,-675,149),(5,-675,700),
                     (6,-675,400),(7,-675,450),(8,38,617),(9,38,617),(10,314,542),
                     (12,313,543),(13,547,665),(14,5,546)):
    if number == 13:
        for side in (-1,1):
            passage(number,x0,x1,side*110,[((x0+x1)/2,'LAUNCH SUPPORT')],
                    f'Deck {number:02d} / {"Port" if side<0 else "Starboard"}')
        continue
    names = {1:'COMMAND GALLERY',2:'BRIDGE',3:'FLEET OPERATIONS',4:'NAVIGATION',5:'PILOT TRAINING',
             6:'RESEARCH AND STORES',7:'SUPPLY AND TRAINING',8:'OBSERVATION',9:'RECREATION',
             10:'OFFICER QUARTERS',12:'CREW SUPPORT',14:'FIGHTER TRANSFER'}
    junctions=[((x0+x1)/2,names[number])]
    if number in (1,2,3):
        junctions=[(57,'BRIDGE LIFTS')]
    if number in (8,9):
        junctions=[(492,'FORWARD CROSS PASSAGE'),(603,'AFT CROSS PASSAGE')]
    if number in (10,12):
        junctions=[(x,'PAIRED STAIRS') for x in (345,466,520)]
    passage(number,x0,x1,0,junctions,f'Deck {number:02d} / Central passage')

for number,elevation in ((1,204.5),(2,197.)):
    passage(number,-717,-682,0,[(-700,'AFT DORSAL LIFTS')],
            f'Deck {number:02d} / Aft dorsal passage', elevation=elevation)

for number in (8,9):
    for side in (-1,1):
        direction='Port' if side<0 else 'Starboard'
        passage(number,474,617,side*132,[(492,'FORWARD CROSS PASSAGE'),(545,'RECREATION'),(603,'AFT CROSS PASSAGE')],
                f'Deck {number:02d} / {direction} recreation')
        z=DECKS[number]
        y0,y1=sorted((side*3,side*129))
        for x in (492,603):
            folder=f'Deck {number:02d} / {direction} cross passages'
            deck('Transverse walking connection',x-2.4,x+2.4,y0+5.8,y1-5.8,z,folder)
            for edge in (x-2.48,x+2.48):
                box('Cross passage wall',(edge-.08,edge+.08,y0+5.8,y1-5.8,z,z+3.5),wall,folder)
            box('Cross passage ceiling',(x-2.56,x+2.56,y0+5.8,y1-5.8,z+3.5,z+3.66),wall,folder,False)

# One full deck-to-deck stair pair has real Fenris treads and walkable landings.
# The two bands of steps are outside the corridor and align with the same portals on all three decks.
def stairs(low, upper, side, x):
    z0,z1=DECKS[low],DECKS[upper]
    folder=f'Decks {low:02d}-{upper:02d} / {"Port" if side<0 else "Starboard"} stairs / {x} m'
    y_start=8.3 if low==12 else 16.2
    lanes=(y_start+1.25,y_start+4.25)
    for flight in (0,1):
        count=12
        run=.31
        rise=(z1-z0)/2/count
        for i in range(count):
            a=(x+i*run) if flight==0 else (x+(count-i-1)*run)
            y=side*lanes[flight]
            height=z0+(flight*count+i+1)*rise
            box('Continuous stair nosing collision',(a,a+run,y-1.2,y+1.2,height-.18,height),
                floor,folder)
            t=spawn(unreal.StaticMeshActor,'Fenris stair tread',(a+run/2,y,height-.06),folder,90)
            mesh=t.static_mesh_component
            mesh.set_static_mesh(step)
            mesh.set_collision_profile_name('NoCollision')
            bounds=step.get_bounds()
            scale=unreal.Vector(120/bounds.box_extent.x,15.5/bounds.box_extent.y,6/bounds.box_extent.z)
            t.set_actor_scale3d(scale)
            offset=t.get_actor_transform().transform_location(bounds.origin)-t.get_actor_location()
            t.add_actor_world_offset(-offset,False,True)
        low_y,high_y=sorted((side*(y_start),side*(y_start+5.5)))
        deck('Halfway switchback landing',x+3.72,x+6.20,low_y,high_y,(z0+z1)/2,folder)
    # Enclose the stair footprint. Only the two proper deck exits remain open.
    def panel(label, a, b, c, d, zl, zh):
        lo, hi = sorted((side*c, side*d))
        box(label,(a,b,lo,hi,zl,zh),wall,folder)

    panel('Inboard stair shaft wall',x,x+6.2,y_start-.12,y_start+.05,z0-.18,z1+3)
    panel('Outboard stair shaft wall',x,x+6.2,y_start+5.45,y_start+5.62,z0-.18,z1+3)
    panel('Switchback back wall',x+6.2,x+6.32,y_start,y_start+5.5,z0-.18,z1+3)
    panel('Stair flight dividing wall',x,x+3.72,y_start+2.45,y_start+3.05,z0-.18,z1+1.08)
    panel('Stairway front divider',x-.12,x,y_start+2.45,y_start+3.05,z0-.18,z1+3)
    panel('Lower exit header and shaft wall',x-.12,x,y_start,y_start+2.45,z0+2.48,z1+3)
    panel('Upper exit lower closure',x-.12,x,y_start+3.05,y_start+5.5,z0-.18,z1)
    panel('Upper exit lintel',x-.12,x,y_start+3.05,y_start+5.5,z1+2.48,z1+3)
    for number,lane in ((low,lanes[0]),(upper,lanes[1])):
        z=DECKS[number]
        # The lower and upper stair bands share the Deck 11 entrance. Join,
        # rather than overlap, their floor slabs at the end of the first band.
        connector = 13.8 if number == 11 and low == 11 else 8.8
        a,b=sorted((side*connector,side*(lane+1.25)))
        deck('Deck exit landing',x-2.3,x,a,b,z,folder)
        sign(number,'STAIRS',x-1.2,side*(lane+1.32),z+2.15,side,folder)

for side in (-1,1):
    for x in (345,466,520):
        stairs(12,11,side,x)
        stairs(11,10,side,x)

# Lift footprints are straight, mirrored reservations, with floors at the actual destination elevations.
for bank,x,numbers in (('Forward bridge',57,(11,3,2,1)),('Aft dorsal',-700,(11,2,1))):
    for side in (-1,1):
        direction='Port' if side<0 else 'Starboard'
        folder=f'{bank} / {direction} lift reservation'
        y=side*10.3
        for number in numbers:
            z = ({1:204.5,2:197.}.get(number,DECKS[number]) if bank=='Aft dorsal' else DECKS[number])
            deck('Lift lobby floor',x-2.4,x+2.4,y-1.6,y+1.6,z,folder)
            for lo,hi in ((x-2.42,x-2.26),(x+2.26,x+2.42)):
                box('Lift jamb reservation',(lo,hi,y-1.6,y+1.6,z,z+3.3),wall,folder,False)

folder='Engineering / Open propulsion hall'
deck('Engineering continuous deck',-932,-737,-27,27,DECK_11,folder)
for side in (-1,1):
    y=side*27.08
    box('Engineering side wall',(-932,-737,y-.08,y+.08,DECK_11,DECK_11+11.5),wall,folder)
for a,b in ((-27,-3),(3,27)):
    box('Engineering access bulkhead',(-737.2,-737,a,b,DECK_11,DECK_11+11.5),wall,folder)
box('Engineering access header',(-737.2,-737,-3,3,DECK_11+4,DECK_11+11.5),wall,folder)
box('Engineering aft closure',(-932.16,-932,-27,27,DECK_11,DECK_11+11.5),wall,folder)
box('Engineering overhead',(-932,-737,-27,27,DECK_11+11.5,DECK_11+11.66),wall,folder)

for x in range(-915,-750,23):
    light = spawn(unreal.PointLight,'Engineering blockout light',(x,0,DECK_11+7.8),folder)
    component = light.get_component_by_class(unreal.PointLightComponent)
    component.set_intensity(3200)
    component.set_attenuation_radius(2400)
    component.set_cast_shadows(False)

plaque_name = 'BP_OrionRoomNumberPlaque'
plaque_path = f'{COLOR_PATH}/{plaque_name}'
plaque_bp = assets.load_asset(plaque_path) if assets.does_asset_exist(plaque_path) else None
if not plaque_bp:
    plaque_factory = unreal.BlueprintFactory()
    plaque_factory.set_editor_property('parent_class', unreal.OrionRoomNumberPlaque)
    plaque_bp = factory.create_asset(plaque_name, COLOR_PATH, unreal.Blueprint, plaque_factory)
    assert plaque_bp
    unreal.BlueprintEditorLibrary.compile_blueprint(plaque_bp)
    assert assets.save_loaded_asset(plaque_bp, False)

sample = spawn(plaque_bp.generated_class(),'Room number plaque sample 11-A01',
               (-484.2,-3.025,DECK_11+1.85),'Deck 11 / Aft room number sample')
sample.set_editor_property('room_number',unreal.Text('11-A01'))
sample.set_editor_property('letter_color',unreal.Color(*PALETTE[5],255))

spawn(unreal.PlayerStart,'Manny / Ops mezzanine entrance',(627,0,DECK_11+1.08),'Deck 11',180)
assert levels.save_current_level()
unreal.log('ORION_CIRCULATION_REVIEW_SAVED decks=14 deck11_length_m=1370 engineering_length_m=195')
