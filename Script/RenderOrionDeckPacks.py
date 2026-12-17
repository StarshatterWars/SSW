"""Export Orion master, wall and detail PNGs from the surveyed deck plans."""
import json
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

from RenderOrionDeckPlans import (
    ACCESS, CONTOURS, CORRIDORS, FLIGHT_DECKS, PALETTE, ROOT, SHIP_X, SHIP_Y,
    SHIP_REFERENCE, TITLES, access_glyph, area_list, ink,
)

OUTPUT=ROOT/'ArtSource/UI/DeckPlans'
DECKS=(*range(1,10),12,13,14)
placement_path=ROOT/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionDeckPackPlacement.json'
PLACEMENTS=json.loads(placement_path.read_text(encoding='utf-8')) if placement_path.is_file() else {}
BG=(13,21,33)
PANEL=(23,38,55)
FOOTPRINT=(42,64,81)
ROUTE=(130,217,215)
MUTED=(174,194,211)
TEXT=(234,241,247)
ROOM_COLORS={
    'Command and operations':(221,177,118),
    'Training and flight ops':(162,182,244),
    'Crew and recreation':(133,201,168),
    'Medical and science':(207,157,234),
    'Engineering and cargo':(159,181,202),
}
FRAMES=(550,450,329,220,73,-39,-170,-325,-480,-650)
REROUTES={5:{6:-19},6:{6:-64},7:{6:-19}}
DETAILS={
    1:(('Command-Gallery','Forward command gallery',48,0,54,45),
       ('Observatory','Aft stellar observatory',-700,0,44,44)),
    2:(('Bridge','Main bridge',48,0,58,52),
       ('Aft-Command','Aft command and watch station',-700,0,48,46),
       ('Dorsal-Connector','Dorsal command connector',-300,0,415,70)),
    3:(('Fleet-Ops','Forward bridge fleet operations',38,0,66,51),),
    4:(('Navigation','Navigation and communications',-550,0,145,47),
       ('Operations','Carrier operations and intelligence',-344,0,145,47)),
    12:(('Launch','Four-lane launch bay',841,0,144,121),
        ('Recovery-Port','Port recovery bay',-456,-260,184,126),
        ('Recovery-Starboard','Starboard recovery bay',-456,260,184,126),
        ('Services-Port','Port service rooms',400,-66,92,30),
        ('Services-Starboard','Starboard service rooms',400,66,92,30),
        ('Staging','Fighter staging and workshops',666,0,75,115)),
    13:(('Transfer','Fighter transfer clearances',-276,0,163,152),
        ('Recovery-Port','Port recovery lift approach',-402,-250,60,58),
        ('Recovery-Starboard','Starboard recovery lift approach',-402,250,60,58),
        ('Shops-Port','Port launch support shops',606,-127,90,44),
        ('Shops','Starboard launch support shops',606,127,90,44)),
    14:(('Engineering','Aft engineering and service access',-772,0,92,76),
        ('Transfer','Fighter transfer and maintenance',275,0,282,55),
        ('Cargo','Cargo receiving and refrigerated stores',778,0,77,62)),
}

def function(label):
    name=label.lower()
    if any(word in name for word in ('medical','medbay','laborator','research','observatory','casualty')):
        return 'Medical and science'
    if any(word in name for word in ('staging','transfer','workshop','store','cargo','freight','service galler','engineering','power','distribution','environmental','supply')):
        return 'Engineering and cargo'
    if any(word in name for word in ('bridge','command','navigation','communications','tactical','duty office','intelligence')):
        return 'Command and operations'
    if any(word in name for word in ('flight','training','pilot','launch','recovery','briefing','stair core')):
        return 'Training and flight ops'
    return 'Crew and recreation'

def deck_areas(deck):
    return area_list(deck)

def box_for(point,bounds):
    x0,x1,y0,y1=bounds
    a,b=point(x0,y0),point(x1,y1)
    return min(a[0],b[0]),min(a[1],b[1]),max(a[0],b[0]),max(a[1],b[1])

def polygon_mask(size,pieces,point):
    mask=Image.new('L',size)
    d=ImageDraw.Draw(mask)
    for p in pieces:
        d.polygon([point(*v) for v in p['outline']],fill=255)
        for ring in p['holes']:
            d.polygon([point(*v) for v in ring],fill=0)
    return mask

def diagram(size,deck,point,areas,visible,whole_ship=False):
    image=Image.new('RGB',size,PANEL)
    sections=CONTOURS[str(deck)]+(FLIGHT_DECKS if deck==12 else [])
    if whole_ship:
        image.paste((28,45,58),mask=polygon_mask(size,SHIP_REFERENCE,point))
    deck_mask=polygon_mask(size,sections,point)
    image.paste(FOOTPRINT,mask=deck_mask)
    d=ImageDraw.Draw(image)
    color=PALETTE[(deck-1)//2]
    for p in sections:
        d.line([point(*v) for v in p['outline']],fill=color,width=2)
        for ring in p['holes']:
            d.line([point(*v) for v in ring],fill=color,width=2)
    # Paint room areas onto the matching footprint only.
    room_layer=Image.new('RGBA',size)
    rd=ImageDraw.Draw(room_layer)
    for _,(name,bounds,reserved) in areas:
        c=ROOM_COLORS[function(name)]
        rd.rectangle(box_for(point,bounds),fill=(*c,115 if reserved else 180),outline=(*c,255),width=3)
    image.paste(room_layer,mask=ImageChops.multiply(deck_mask,room_layer.getchannel('A')))
    routes=polygon_mask(size,CORRIDORS[str(deck)],point)
    if deck not in (11,12):
        routes=ImageChops.multiply(routes,deck_mask)
    image.paste(ROUTE,mask=routes)
    placement=PLACEMENTS.get(str(deck),{})
    image.paste((90,146,174),mask=polygon_mask(size,placement.get('routes',[]),point))
    d=ImageDraw.Draw(image)
    rooms=placement.get('rooms',[])
    if deck in (4,5,6,7,8,9):
        index=json.loads((Path(__file__).resolve().parents[1]/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionRoomIndex.json').read_text(encoding='utf8'))
        rooms=[r for r in index['decks'][str(deck)]['rooms'] if r.get('bounds') and r.get('door')]
    for room in rooms:
        a,b,c,e=room['bounds']
        d.rectangle(box_for(point,(a,c,b,e)),fill=ROOM_COLORS[function(room['name'])])
        if not whole_ship:
            x,y=point(*room['door'])
            d.line((x-4,y,x+4,y),fill=TEXT,width=2)
    taken=[]
    def callout(p):
        px,py=p
        w,h=size
        px=max(33,min(w-33,px))
        py=max(33,min(h-33,py))
        candidates=[(px+dx,py+dy) for dy in (0,-54,54,-107,107,-160,160)
                    for dx in (0,-53,53,-108,108)]
        target=next((q for q in candidates if 30<q[0]<w-30 and 30<q[1]<h-30
                     and all((q[0]-r[0])**2+(q[1]-r[1])**2>46**2 for r in taken)),(px,py))
        taken.append(target)
        d.line((*p,*target),fill=MUTED,width=2)
        return target
    for index,(_,bounds,reserved) in areas:
        x0,x1,y0,y1=bounds
        a,b,c,e=visible
        center=(max(a,x0)+min(c,x1))/2,(max(b,y0)+min(e,y1))/2
        x,y=callout(point(*center))
        d.ellipse((x-18,y-18,x+18,y+18),fill=BG if reserved else color,outline=color,width=3)
        ink(d,(x,y),str(index),24,TEXT if reserved else BG,True,'mm')
    for kind,x,y,_ in ACCESS[str(deck)]:
        a,b,c,e=visible
        if not (a<=x<=c and b<=y<=e):
            continue
        x,y=callout(point(x,y))
        d.ellipse((x-17,y-17,x+17,y+17),fill=BG,outline=MUTED,width=2)
        access_glyph(d,x,y,kind,.8)
    return image

def master(deck,wall=None):
    image=Image.new('RGB',(3840,2160),BG)
    d=ImageDraw.Draw(image)
    color=PALETTE[(deck-1)//2]
    d.rectangle((0,0,3840,18),fill=color)
    ink(d,(116,65),f'ORION  /  DECK {deck:02d}',63,color,True)
    ink(d,(108,142),'Master plan' if wall is None else 'Deck plan',145,TEXT,True)
    ink(d,(116,315),TITLES[deck-1],54,MUTED)
    if wall:
        ink(d,(3716,118),f'{wall.upper()} WALL',46,MUTED,True,'rt')
    x0,x1=SHIP_X
    y0,y1=SHIP_Y
    scale=min(3435/(x1-x0),795/(y1-y0))
    mirror=-1 if wall=='Starboard' else 1
    def point(x,y):
        return round(1800+(x-(x0+x1)/2)*scale*mirror),round(475+(y-(y0+y1)/2)*scale)
    areas=list(enumerate(deck_areas(deck),1))
    board=diagram((3600,945),deck,point,areas,(x0,y0,x1,y1),whole_ship=True)
    image.paste(board,(120,450))
    ink(d,(178,481),'FORWARD' if mirror<0 else 'AFT',39,TEXT,True)
    ink(d,(3660,481),'AFT' if mirror<0 else 'FORWARD',39,TEXT,True,'rt')
    ink(d,(1920,480),'PORT',30,MUTED,True,'mt')
    ink(d,(1920,1343),'STARBOARD',30,MUTED,True,'mt')
    bx,by=180,1332
    end=bx+round(100*scale)
    d.line((bx,by,end,by),fill=MUTED,width=4)
    ink(d,(bx,by+14),'100 m',26,MUTED)
    ink(d,(120,1425),'MAJOR ROOM AREAS',47,TEXT,True)
    for i,(number,(name,_,reserved)) in enumerate(areas):
        row,col=divmod(i,2)
        x,y=120+col*1810,1504+row*(87 if len(areas)>10 else 94)
        d.rounded_rectangle((x,y,x+1740,y+81),radius=16,fill=PANEL)
        d.rectangle((x+30,y+24,x+59,y+53),fill=ROOM_COLORS[function(name)])
        ink(d,(x+80,y+20),f'{number:02d}  {name}',38,TEXT,True)
        if reserved:
            ink(d,(x+1694,y+24),'PLANNED',27,MUTED,True,'rt')
    d.line((120,2055,164,2055),fill=ROUTE,width=8)
    ink(d,(185,2037),'Corridors and transfer routes',31,MUTED)
    access_glyph(d,795,2057,'Stairs')
    ink(d,(824,2037),'Stairs',31,MUTED)
    access_glyph(d,1018,2057,'Lift')
    ink(d,(1048,2037),'Lift',31,MUTED)
    if str(deck) in PLACEMENTS:
        d.line((1200,2055,1244,2055),fill=(90,146,174),width=8)
        ink(d,(1265,2037),'New service corridors',31,MUTED)
    if any(reserved for _,(_,_,reserved) in areas):
        ink(d,(3710,2037),'Outlined numbers mark planned areas',31,MUTED,False,'rt')
    return image

def detail(deck,title,cx,cy,hx,hy):
    image=Image.new('RGB',(1920,1700),BG)
    d=ImageDraw.Draw(image)
    color=PALETTE[(deck-1)//2]
    d.rectangle((0,0,1920,11),fill=color)
    ink(d,(90,65),f'ORION  /  DECK {deck:02d}',42,color,True)
    ink(d,(90,124),title,78 if len(title)<26 else 58,TEXT,True)
    ink(d,(1830,100),'DECK DETAIL',32,MUTED,True,'rt')
    scale=min(1510/(2*hx),1010/(2*hy))
    def point(x,y):
        return round(870+(x-cx)*scale),round(580+(y-cy)*scale)
    bounds=(cx-870/scale,cy-580/scale,cx+870/scale,cy+580/scale)
    a,b,c,e=bounds
    areas=[(i,r) for i,r in enumerate(deck_areas(deck),1)
           if r[1][0]<c and r[1][1]>a and r[1][2]<e and r[1][3]>b]
    local=[r for r in PLACEMENTS.get(str(deck),{}).get('rooms',[])
           if deck in (12,13,14) and a<r['door'][0]<c and b<r['door'][1]<e]
    local.sort(key=lambda r:(r['door'][0],r['side']))
    board=diagram((1740,1160),deck,point,[] if local else areas,bounds)
    if local:
        labels=ImageDraw.Draw(board)
        for room in local:
            left,top,right,bottom=room['bounds']
            px,py=point((left+right)/2,(top+bottom)/2)
            ink(labels,(px,py),room['code'],min(23,int((right-left)*scale/7)),BG,True,'mm')
        for j,room in enumerate(local):
            row,col=divmod(j,2)
            x,y=95+col*910,1455+row*46
            ink(d,(x,y),room['code'],26,ROOM_COLORS[function(room['name'])],True)
            ink(d,(x+165,y),room['name'],26,TEXT)
        areas=[]
    image.paste(board,(90,270))
    ink(d,(117,294),'AFT',27,TEXT,True)
    ink(d,(1805,294),'FORWARD',27,TEXT,True,'rt')
    ink(d,(960,294),'PORT',26,MUTED,True,'mt')
    ink(d,(960,1384),'STARBOARD',26,MUTED,True,'mt')
    bar=max(10,round(110/scale/5)*5)
    dx=round(bar*scale)
    d.line((120,1390,120+dx,1390),fill=MUTED,width=3)
    ink(d,(120,1352),f'{bar} m',25,MUTED)
    for i,(number,(name,_,reserved)) in enumerate(areas):
        row,col=divmod(i,2)
        x,y=95+col*912,1463+row*47
        d.rectangle((x,y+4,x+24,y+28),fill=ROOM_COLORS[function(name)])
        ink(d,(x+38,y),f'{number:02d}  {name}'+(' · planned' if reserved else ''),27,TEXT,True)
    ink(d,(95,1650),'Cyan marks retained routes. Blue marks new corridors. White ticks mark room entrances.',25,MUTED)
    return image

def save(bitmap,name):
    path=OUTPUT/name
    size=bitmap.size
    bitmap.save(path,optimize=True)
    with Image.open(path) as check:
        assert check.size==size and check.mode=='RGB'
        check.verify()

def main():
    OUTPUT.mkdir(parents=True,exist_ok=True)
    for deck in DECKS:
        prefix=f'D{deck:02d}'
        save(master(deck),f'{prefix}-Master.png')
        for wall in ('Port','Starboard'):
            save(master(deck,wall),f'{prefix}-{wall}Wall.png')
        if 5<=deck<=9:
            for frame,x in enumerate(FRAMES,1):
                x=REROUTES.get(deck,{}).get(frame,x)
                save(detail(deck,f'FRAME {frame:02d}',x,0,55,40),f'{prefix}-F{frame:02d}.png')
        for code,title,x,y,hx,hy in DETAILS.get(deck,()):
            save(detail(deck,title,x,y,hx,hy),f'{prefix}-{code}.png')
        print(f'{prefix} exported',flush=True)

if __name__=='__main__':
    main()
