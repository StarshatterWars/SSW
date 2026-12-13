"""Render Orion's room-area deck plans in both wall orientations."""
from pathlib import Path
import json
from PIL import Image, ImageChops, ImageDraw, ImageFont

from OrionDeckPalette import PALETTE
from OrionForwardDeckLayout import ZONES

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / 'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
CONTOURS = json.loads((OUTPUT / 'OrionDeckPlanContours.json').read_text())
CORRIDORS = json.loads((OUTPUT / 'OrionDeckPlanCorridors.json').read_text())
ACCESS = json.loads((OUTPUT / 'OrionDeckPlanAccess.json').read_text())
W, H = 3840, 2160
FONT = Path('C:/Windows/Fonts')
TITLES = (
    'Command gallery and observatory', 'Bridge and aft command',
    'Fleet operations and dorsal connector', 'Navigation and communications',
    'Pilot training', 'Research and stores', 'Training and distribution',
    'Upper recreation', 'Lower recreation', 'Officer quarters',
    'Ops mezzanine and crew services', 'Launch and recovery',
    'Fighter transfer clearance', 'Cargo and fighter transport',
)
# Areas installed or reserved outside the original forward-area blockout.
# Bounds use the same carrier-local metres as the deck footprint.
ADDITIONS = {
    2: [('Command staterooms',(103,132,-18,18),False)],
    5: [('Port and starboard stair cores',(627,646,-50,50),False)],
    6: [('Medical and research rooms',(606,630,-18,18),False)],
    7: [('Crew training rooms',(600,626,-30,30),False)],
    10: [('Officer and crew quarters',(626,646,-58,58),False),
         ('Local medbay',(545,560,11,25),False),
         ('Port observation room',(632,671,-213,-187),False),
         ('Starboard observation room',(632,671,187,213),False)],
    11: [('Flight Ops mezzanine',(701,715,-102,102),False),
         ('Tactical planning and crew services',(548,607,-37,37),True),
         ('Aft crew support and mess',( -510,-462,-34,34),False),
         ('Engineering service galleries',(-936,-749,22,34),True)],
    12: [('Four-lane launch bay',(718,962,-104,104),False),
         ('Port recovery bay',(-626,-287,-374,-146),False),
         ('Starboard recovery bay',(-626,-287,146,374),False),
         ('Fighter staging and workshops',(618,717,-104,104),True)],
    13: [('Port recovery lift approach',(-433,-373,-285,-223),False),
         ('Starboard recovery lift approach',(-433,-373,223,285),False),
         ('Fighter transfer clearances',(-426,-127,-133,133),False)],
    14: [('Aft engineering and service access',(-864,-657,-60,60),True)],
}
LABELS = {
    'Forward bridge command gallery':'Forward command gallery',
    'Aft stellar observatory and observation lounge':'Aft stellar observatory and lounge',
    'Aft command offices, briefing and watch station':'Aft command and watch station',
    'Conference rooms and duty offices':'Conference and duty offices',
    'Flight planning and training classrooms':'Flight planning and classrooms',
    'Secondary medical and casualty staging':'Medical and casualty staging',
    'Materials and instrumentation research labs':'Materials research laboratories',
    'Flight medicine and life sciences labs':'Flight medicine laboratories',
    'Port forward window recreation':'Port recreation deck',
    'Starboard forward window recreation':'Starboard recreation deck',
    'Refrigerated stores and freight marshalling':'Refrigerated stores and marshalling',
}

def font(size, bold=False):
    return ImageFont.truetype(str(FONT / ('segoeuib.ttf' if bold else 'segoeui.ttf')), size)

def ink(draw, position, label, size, color, bold=False, anchor='lt'):
    draw.text(position, label, font=font(size,bold), fill=color, anchor=anchor)

def area_list(deck):
    grouped=[]
    for n,name,bounds,kind in ZONES:
        if n!=deck or kind=='circulation' or (deck==3 and name.startswith('Forward command lift')):
            continue
        # Match the D3 occupied footprint; the dorsal offices are on the aft pad.
        bounds = (-667,-623,-43,43) if deck==3 and name.startswith('Command offices') else bounds[:4]
        grouped.append((LABELS.get(name,name),bounds,deck not in (1,2,3,8,9)))
    grouped.extend(ADDITIONS.get(deck,()))
    if deck==7:
        for side,prefix in ((-1,'Port'),(1,'Starboard')):
            for title,a,b in (('Weapons Center',-745,-718),('Obstacle Course',-718,-709)):
                grouped.append((prefix+' GROPOS '+title,(a,b,min(3*side,27*side),max(3*side,27*side)),False))
    if deck in (8,9):
        grouped=grouped[4:]
        index=json.loads((OUTPUT/'OrionRoomIndex.json').read_text(encoding='utf8'))
        for r in index['decks'][str(deck)]['rooms']:
            if r.get('source')=='OrionRecreation':
                a,b,c,d=r['bounds']
                grouped.append((('Port ' if r['side']<0 else 'Starboard ')+r['name'],(a,c,b,d),False))
    if 4<=deck<=9:
        data=json.loads((OUTPUT/'OrionRoomIndex.json').read_text(encoding='utf8'))
        for room in data['decks'][str(deck)]['rooms']:
            if room.get('source')=='OrionEVA':
                a,b,c,d=room['bounds']
                grouped.append((room['code']+' airlock',(a,c,b,d),False))
    if deck==11:
        return [('Flight Ops mezzanine',(701,715,-102,102),False),
                ('Briefing and planning',(530,570,-18,18),False),
                ('Medbay and medical stores',(440,460,-34,34),False),
                ('Locker rooms and crew services',(319,362,-34,34),False),
                ('Training, administration and triage',(200,260,-18,18),False),
                ('Duty offices and records',(54,92,-18,18),False),
                ('Squadron bars',(-58,-20,-18,18),False),
                ('Ship Store and maintenance',(-125,-95,-19,19),False),
                ('Officer cabins',(-380,-246,-14,14),False),
                ('Officers Club and mess',(-452,-428,-18,18),False),
                ('Crew berths and support',(-497,-463,-34,34),False),
                ('Aft support and stores',(-669,-631,-18,18),False)]
    if deck==12:
        grouped[:2]=[('Uniform issue, laundry and crew support',(337,477,65,75),False),
                     ('Power, maintenance and environmental services',(337,477,-75,-65),False)]
    if deck==13:
        grouped[0]=('Starboard launch support and maintenance',(564,651,122,132),False)
        grouped.append(('Port launch support and maintenance',(564,651,-132,-122),False))
    if deck==14:
        grouped[1:]=[('Port cargo receiving, inspection and stores',(727,831,-59,-49),False),
                     ('Starboard cargo receiving, inspection and stores',(727,831,49,59),False),
                     ('Port engineering and damage control',(-824,-722,-59,-49),False),
                     ('Starboard engineering and damage control',(-824,-722,49,59),False)]
    return grouped

FLIGHT_DECKS = [
    dict(outline=[(a,c),(b,c),(b,d),(a,d),(a,c)],holes=[])
    for a,b,c,d in ((718,962,-104,104),(-626,-287,-374,-146),(-626,-287,146,374))
]
SHIP_REFERENCE = [piece for deck in CONTOURS.values() for piece in deck] + FLIGHT_DECKS
SHIP_POINTS = [point for piece in SHIP_REFERENCE for point in piece['outline']]
SHIP_X = min(x for x,_ in SHIP_POINTS),max(x for x,_ in SHIP_POINTS)
SHIP_Y = min(y for _,y in SHIP_POINTS),max(y for _,y in SHIP_POINTS)

def access_glyph(draw,x,y,kind,scale=1):
    def xy(a,b):return x+a*scale,y+b*scale
    if kind=='Stairs':
        draw.line([xy(a,b) for a,b in ((-11,8),(-11,3),(-5,3),(-5,-2),(1,-2),(1,-7),(10,-7))],
                  fill=(235,248,252),width=max(2,round(3*scale)))
    else:
        draw.rectangle((*xy(-9,-9),*xy(9,9)),outline=(235,248,252),width=max(2,round(2*scale)))
        draw.line((*xy(0,-8),*xy(0,8)),fill=(235,248,252),width=max(1,round(2*scale)))

def draw_plan(deck, wall):
    background=(13,21,33)
    board=(21,35,50)
    accent=PALETTE[(deck-1)//2]
    text=(238,244,249)
    muted=(181,201,216)
    im=Image.new('RGB',(W,H),background)
    draw=ImageDraw.Draw(im)
    draw.rectangle((0,0,W,20),fill=accent)
    ink(draw,(140,102),'ORION',72,muted,True)
    ink(draw,(136,195),f'DECK {deck:02d}',154,accent,True)
    ink(draw,(142,377),TITLES[deck-1],67,text,True)
    ink(draw,(W-145,123),f'{wall.upper()} WALL',68,text,True,'rt')

    panel=(140,508,W-140,1460)
    draw.rounded_rectangle(panel, radius=36, fill=board)
    draw.rectangle((258,630,3582,1354), fill=(18,29,42))
    for x in range(258,3582,100):
        draw.line((x,630,x,1354), fill=(27,43,58),width=2)
    for y in range(654,1354,100):
        draw.line((258,y,3582,y), fill=(27,43,58),width=2)

    pieces=CONTOURS[str(deck)]+(FLIGHT_DECKS if deck==12 else [])
    # Use the directory's common fore-to-aft framing for every deck;
    # the dim reference keeps compact bridge and dorsal decks in context.
    scale=min(3120/(SHIP_X[1]-SHIP_X[0]),650/(SHIP_Y[1]-SHIP_Y[0]))
    middle=sum(SHIP_X)/2
    vertical=sum(SHIP_Y)/2
    facing=1 if wall=='Port' else -1
    def point(x,y):
        return (round(W/2+(x-middle)*scale*facing), round(992+(y-vertical)*scale))

    silhouette=Image.new('L',im.size)
    ref=ImageDraw.Draw(silhouette)
    for piece in SHIP_REFERENCE:
        ref.polygon([point(*p) for p in piece['outline']],fill=115)
    im.paste((33,49,65),(0,0,W,H),silhouette)

    mask=Image.new('L',im.size,0)
    md=ImageDraw.Draw(mask)
    for piece in pieces:
        md.polygon([point(*p) for p in piece['outline']],fill=255)
        for hole in piece['holes']:
            md.polygon([point(*p) for p in hole],fill=0)
    im.paste((32,50,67),(0,0,W,H),mask)
    draw=ImageDraw.Draw(im)
    areas=area_list(deck)
    layer=Image.new('RGB',im.size)
    highlights=Image.new('L',im.size)
    ld=ImageDraw.Draw(layer)
    hd=ImageDraw.Draw(highlights)
    area_boxes=[]
    for label,(left,right,port,stbd),reserved in areas:
        p0,p1=point(left,port),point(right,stbd)
        x0,x1=sorted((p0[0],p1[0]))
        y0,y1=sorted((p0[1],p1[1]))
        rect=(x0,y0,x1,y1)
        ld.rectangle(rect,fill=tuple(round(q*(.52 if reserved else .73)) for q in accent),
                     outline=accent,width=4)
        hd.rectangle(rect,fill=255)
        area_boxes.append((rect,reserved))
    im.paste(layer,(0,0),ImageChops.multiply(mask,highlights))
    draw=ImageDraw.Draw(im)
    for piece in pieces:
        draw.line([point(*p) for p in piece['outline']],fill=accent,width=4,joint='curve')
        for hole in piece['holes']:
            draw.line([point(*p) for p in hole],fill=accent,width=3,joint='curve')
    route_mask=Image.new('L',im.size)
    routes=ImageDraw.Draw(route_mask)
    for piece in CORRIDORS[str(deck)]:
        outline=[point(*p) for p in piece['outline']]
        routes.polygon(outline,fill=255)
        routes.line(outline,fill=255,width=3)
        for hole in piece['holes']:
            routes.polygon([point(*q) for q in hole],fill=0)
    im.paste((118,218,214),(0,0,W,H),route_mask)
    draw=ImageDraw.Draw(im)
    if deck in (12,13,14):
        pack=json.loads((OUTPUT/'OrionDeckPackPlacement.json').read_text())[str(deck)]
        for route in pack['routes']:
            draw.polygon([point(*p) for p in route['outline']],fill=(118,218,214))
        for room in pack['rooms']:
            a,b,c,e=room['bounds']
            x,y=point(a,b)
            xx,yy=point(c,e)
            draw.rectangle((min(x,xx),min(y,yy),max(x,xx),max(y,yy)),outline=text,width=2)
            x,y=point(*room['door'])
            draw.line((x-4,y,x+4,y),fill=text,width=4)
    placed=[]
    for index,((x0,y0,x1,y1),reserved) in enumerate(area_boxes,1):
        px,py=(x0+x1)//2,(y0+y1)//2
        # Separate callouts that share compact bridge and recreation areas.
        spots=[(px,py),(px,py-65),(px,py+65),(px-68,py),(px+68,py),
               (px-68,py-65),(px+68,py+65),(px,py-130),(px,py+130)]
        x,y=next((p for p in spots if all((p[0]-q[0])**2+(p[1]-q[1])**2>58**2 for q in placed)),spots[0])
        placed.append((x,y))
        if (x,y)!=(px,py):
            draw.line((x,y,px,py),fill=accent,width=4)
        draw.ellipse((x-27,y-27,x+27,y+27),fill=background if reserved else accent,outline=accent,width=4)
        ink(draw,(x,y),str(index),35,text if reserved else background,True,'mm')

    # Spread neighboring access icons with leaders while preserving their real anchors.
    for kind,x,y,_ in ACCESS[str(deck)]:
        px,py=point(x,y)
        candidates=[(px+dx,py+dy) for dy in (-34,35,-69,70,0) for dx in (0,-43,43,-86,86)]
        loc=next((q for q in candidates if 278<q[0]<3560 and 651<q[1]<1333
                  and all((q[0]-a)**2+(q[1]-b)**2>50**2 for a,b in placed)),(px,py))
        x,y=loc
        placed.append(loc)
        draw.line((px,py,x,y),fill=(181,201,216),width=2)
        draw.ellipse((x-18,y-18,x+18,y+18),fill=background,outline=(181,201,216),width=2)
        access_glyph(draw,x,y,kind)

    for edge_x,caption in ((258,'AFT' if facing==1 else 'FORWARD'),(3582,'FORWARD' if facing==1 else 'AFT')):
        ink(draw,(edge_x,556),caption,53,text,True,'lt' if edge_x==258 else 'rt')
    ink(draw,(W/2,555),'PORT',44,muted,True,'mt')
    ink(draw,(W/2,1397),'STARBOARD',44,muted,True,'mt')
    meters=100
    bar=round(meters*scale)
    draw.line((258,1390,258+bar,1390),fill=muted,width=5)
    for x in (258,258+bar):
        draw.line((x,1381,x,1399),fill=muted,width=4)
    ink(draw,(258,1414),f'{meters} m',32,muted)
    draw.line((2080,1419,2150,1419),fill=(118,218,214),width=7)
    ink(draw,(2170,1410),'CORRIDORS / TRANSFER',31,muted)
    access_glyph(draw,3040,1420,'Stairs')
    ink(draw,(3070,1410),'STAIRS',31,muted)
    access_glyph(draw,3340,1420,'Lift')
    ink(draw,(3370,1410),'LIFTS',31,muted)

    ink(draw,(140,1511),'MAJOR ROOM AREAS',64,text,True)
    if any(reserved for _,_,reserved in areas):
        ink(draw,(W-140,1530),'OUTLINED MARKER = RESERVED AREA',37,muted,False,'rt')
    rows=(len(areas)+1)//2
    for index,(label,_,reserved) in enumerate(areas):
        col,row=divmod(index,rows)
        x=145+col*1800
        y=1624+row*(81 if rows>5 else 105)
        draw.rounded_rectangle((x,y,x+63,y+57),radius=11,fill=background if reserved else accent,outline=accent,width=4)
        ink(draw,(x+31,y+28),str(index+1),35,text if reserved else background,True,'mm')
        size=52
        while draw.textlength(label,font=font(size,True))>1590:
            size-=1
        ink(draw,(x+92,y+9),label,size,text,True)
    return im

def main():
    for deck in range(14,0,-1):
        for wall in ('Port','Starboard'):
            image=draw_plan(deck,wall)
            image.save(OUTPUT / f'Orion_D{deck:02d}_{wall}Wall.png',optimize=True)

if __name__ == '__main__':
    main()
