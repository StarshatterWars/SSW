"""Render a review plan for Orion's Deck 10 replacement layout."""
from pathlib import Path
import json

from PIL import Image, ImageDraw, ImageFont
from shapely.geometry import LineString, Polygon, box
from shapely.ops import unary_union

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
OUT = ROOT/'ArtSource/UI'
FONT = Path('C:/Windows/Fonts')
WIDTH, HEIGHT = 3840, 2160
BG, PANEL, TEXT, MUTED = '#0D1622', '#172637', '#EAF1F7', '#AEC2D2'
ORANGE, CYAN, BLUE = '#DD985E', '#88D8D5', '#829DDA'
COLORS = {
    'Officers quarters': '#A6B5EF',
    'Officers club': '#ED9C91',
    'Officers mess': '#ED9C91',
    'Crew lounge': '#85C9A8',
    'Quiet rooms': '#85C9A8',
    'Crew berths': '#A6B5EF',
    'Communal heads': '#82CCD6',
    'Medbay': '#CF9DEA',
    'Crew services': '#85C9A8',
    'Duty offices': '#DDB176',
    'Stores': '#9FB5CA',
    'Workshops': '#9FB5CA',
}

def read(kind):
    return json.loads((DATA/f'OrionDeckPlan{kind}.json').read_text(encoding='utf-8'))['10']

def shapes(kind):
    return unary_union([Polygon(r['outline'],r['holes']).buffer(0) for r in read(kind)])

def pieces(geometry):
    if geometry.geom_type == 'Polygon':
        yield geometry
    elif hasattr(geometry, 'geoms'):
        for item in geometry.geoms:
            yield from pieces(item)

slab = shapes('Contours')
retained = shapes('Corridors').intersection(slab)
access = read('Access')
frames = [572,450,329,220,73,-39,-110,-440,-480,-650]
# Segment the spine where the welded deck ends. The side passages and frames
# reconnect across the local central cutout only where both ends have slab.
spines = [box(a,-3,b,3) for a,b in [(-820,-433),(-121,38),(50,632)]]
sides = [box(a,min(s*lo,s*hi),b,max(s*lo,s*hi))
         for s in (-1,1) for a,b,lo,hi in [
             (-650,-440,23.5,29.5),(-367,-108,36,42),(-110,35,23.5,29.5),
             (51,112,23.5,29.5),(120,617,23.5,29.5)]]
returns = [box(x-3,-42,x+3,42) for x in (-110,-39,73,140,617)]
transverse = [box(x-3,-29.5,x+3,29.5) for x in frames]
approaches = []
for side in (-1,1):
    def branch(x0,x1,y0,y1):
        return box(x0,min(side*y0,side*y1),x1,max(side*y0,side*y1))
    approaches.extend((branch(626,632,0,62), branch(629,636,58,64),
                       branch(629,636.4,5,10), branch(112.5,118.5,26,38)))
approaches.append(box(123,0,128.5,4))
proposed = unary_union(spines+sides+returns+transverse+approaches).intersection(slab)
walk = unary_union((retained,proposed))
room_specs = [
    (606, 'Officers quarters', 0), (550, 'Medbay', 0), (496, 'Officers quarters', 0),
    (411, 'Officers club', 0), (383, 'Officers mess', 0),
    (301, 'Crew lounge', 0), (267, 'Quiet rooms', 0),
    (186, 'Duty offices', 0), (155, 'Officers quarters', 0), (97, 'Crew services', 0),
    (15, 'Stores', 0), (-15, 'Quiet rooms', 0), (-82, 'Communal heads', 0),
    (-166, 'Workshops', 42), (-213, 'Stores', 42), (-266, 'Crew berths', 42),
    (-320, 'Communal heads', 42), (-353, 'Crew berths', 42),
    (-459, 'Crew services', 0), (-521, 'Crew berths', 0),
    (-551, 'Communal heads', 0), (-592, 'Crew berths', 0), (-623, 'Stores', 0),
    (-690, 'Workshops', 0), (-736, 'Stores', 0), (-778, 'Crew berths', 0),
]
rooms = []
for x,name,edge in room_specs:
    depth = 11 if not edge else 14
    frontage = 16 if name not in ('Officers club','Officers mess','Crew berths') else 23
    inner = edge or 3
    for side in (-1,1):
        a,b = sorted((side*inner,side*(inner+depth)))
        shape = box(x-frontage/2,a,x+frontage/2,b)
        assert slab.covers(shape), (name,x,side,'floor opening')
        assert walk.intersection(shape).area < .1, (name,x,side,'corridor')
        assert walk.distance(LineString([(x-1,side*inner),(x+1,side*inner)])) < .001, (name,x,side,'disconnected')
        assert not any(shape.intersection(other).area > .1 for *_,other in rooms)
        rooms.append((x,name,side,inner,shape))

if __name__ == '__main__':
    image=Image.new('RGB',(WIDTH,HEIGHT),BG)
    draw=ImageDraw.Draw(image)

    def text(x,y,string,size,fill=TEXT,bold=False,anchor='lt'):
        font=ImageFont.truetype(str(FONT/('segoeuib.ttf' if bold else 'segoeui.ttf')),size)
        draw.text((x,y),string,font=font,fill=fill,anchor=anchor)

    def xy(x,y):
        return round(2098+x*1.58),round(862+y*1.58)

    def plot(geometry,fill,outline=None):
        for p in pieces(geometry):
            draw.polygon([xy(*v) for v in p.exterior.coords],fill=fill,outline=outline,width=2)
            for hole in p.interiors:
                draw.polygon([xy(*v) for v in hole.coords],fill=PANEL)

    draw.rectangle((0,0,WIDTH,18),fill=ORANGE)
    text(116,62,'ORION  /  DECK 10',58,ORANGE,True)
    text(108,135,'Master plan',145,TEXT,True)
    text(116,293,'Officers’ deck and crew services',48,MUTED)
    text(3715,118,'REPLACEMENT LAYOUT',40,MUTED,True,'rt')
    draw.rounded_rectangle((110,415,3730,1336),radius=28,fill=PANEL)
    plot(slab,'#2B4256','#63778D')
    plot(proposed,BLUE)
    plot(retained,CYAN)
    for x,name,side,entry,shape in rooms:
        plot(shape,COLORS[name])
        px,py=xy(x,side*entry)
        draw.line((px-4,py,px+4,py),fill=TEXT,width=2)
    for i,x in enumerate(frames,1):
        px,py=xy(x,-29.5)
        row=477 if i%2 else 532
        draw.line((px,row+33,px,py-7),fill='#63859C',width=2)
        text(px,row,f'F{i:02d}',32,CYAN,True,'mt')
    for kind,x,y,name in access:
        px,py=xy(x,y)
        farther = -1 if y<0 else 1
        if name=='Bridge lift':
            tx,ty=px+80,py+106
        elif name=='Freight lift':
            tx,ty=px-45,py+farther*110
        elif kind=='Stairs':
            tx,ty=px+97,py+farther*140
        else:
            tx,ty=px+86,py+farther*53
        draw.line((px,py,tx,ty),fill=MUTED,width=2)
        draw.ellipse((tx-13,ty-13,tx+13,ty+13),fill=ORANGE if kind=='Lift' else CYAN)
        text(tx+20,ty,name,23,TEXT,True,'lm')
    for i,(x,name,side,entry,shape) in enumerate(rooms[1::2],1):
        px,py=xy(x,shape.centroid.y)
        callout=956+58*(i%3)
        if -380<x<-127:
            callout+=33
        draw.line((px,py,px,callout-12),fill='#8398AE',width=2)
        text(px,callout,f'{i:02d}',24,TEXT,True,'mt')
    text(180,442,'AFT',34,TEXT,True)
    text(3650,442,'FORWARD',34,TEXT,True,'rt')
    text(1910,439,'PORT',28,MUTED,True,'mt')
    text(1910,1291,'STARBOARD',28,MUTED,True,'mt')
    for x,caption in [(-403,'FIGHTER TRANSFER GAP'),(44,'FULL-WIDTH DECK BREAK')]:
        px,_=xy(x,0)
        text(px,1251,caption,24,ORANGE,True,'mt')

    def frame_for(x):
        # Do not assign a room to a frame across one of the slab breaks.
        candidates = (range(1,6) if x>44 else range(6,8) if x>-379 else range(8,11))
        return min(candidates,key=lambda f:abs(frames[f-1]-x))

    pairs = list(enumerate(rooms[1::2],1))
    by_frame = {frame:[(i,r) for i,r in pairs if frame_for(r[0])==frame]
                for frame in range(1,11)}
    assert sum(map(len,by_frame.values()))==26

    for x,col,label in ((116,BLUE,'Proposed corridors'),(700,CYAN,'Retained corridors'),(1280,ORANGE,'Lift landing')):
        draw.rectangle((x,1372,x+28,1400),fill=col)
        text(x+42,1369,label,31,MUTED)
    text(116,1450,'FRAME ROOM KEY',43,TEXT,True)
    for frame, entries in by_frame.items():
        row,col=divmod(frame-1,5)
        x,y=116+col*729,1525+row*229
        draw.rounded_rectangle((x,y,x+690,y+208),radius=16,fill=PANEL)
        text(x+20,y+15,f'F{frame:02d}',35,CYAN,True)
        for index,(number,(_,name,*_)) in enumerate(entries):
            column,line=divmod(index,3)
            xx,yy=x+25+column*332,y+70+line*43
            draw.rectangle((xx,yy,xx+21,yy+21),fill=COLORS[name])
            text(xx+31,yy-4,f'{number:02d}  {name}',27,TEXT,True)
    text(118,2016,'Room numbers identify mirrored port and starboard pairs.',30,MUTED)
    text(118,2076,'Separated slab sections require a separately planned connection.',30,MUTED)

    def save_png(bitmap, name, size):
        destination=OUT/name
        bitmap.save(destination,optimize=True)
        with Image.open(destination) as check:
            assert check.size==size and check.mode=='RGB'
            check.verify()

    save_png(image,'D10-Master.png',(WIDTH,HEIGHT))

    def render_frame(frame, entries):
        global image, draw, xy
        image=Image.new('RGB',(1920,1700),BG)
        draw=ImageDraw.Draw(image)
        draw.rectangle((0,0,1920,11),fill=ORANGE)
        text(90,65,'ORION  /  DECK 10',42,ORANGE,True)
        text(90,124,f'FRAME {frame:02d}',96,TEXT,True)
        text(1830,107,'REPLACEMENT ROOM PLAN',32,MUTED,True,'rt')
        draw.rounded_rectangle((88,268,1832,1492),radius=24,fill=PANEL)

        center=frames[frame-1]
        room_shapes=[r[-1] for _,r in entries]
        xmin=min([center-40]+[r.bounds[0]-8 for r in room_shapes])
        xmax=max([center+40]+[r.bounds[2]+8 for r in room_shapes])
        scale=min(15,1580/(xmax-xmin),990/136)
        midpoint=(xmin+xmax)/2
        xy=lambda x,y:(round(960+(x-midpoint)*scale),round(881+y*scale))
        view=box(xmin,-68,xmax,68)
        plot(slab.intersection(view),'#243A4C','#627A8C')
        plot(proposed.intersection(view),BLUE)
        plot(retained.intersection(view),CYAN)
        for number,(x,name,_,edge,shape) in entries:
            for side in (-1,1):
                a,b,c,d=shape.bounds
                room=shape if side>0 else box(a,-d,c,-b)
                plot(room,COLORS[name])
                px,py=xy(x,room.centroid.y)
                text(px,py,f'{number:02d}',26,BG,True,'mm')
                px,py=xy(x,side*edge)
                draw.line((px-9,py,px+9,py),fill=TEXT,width=4)
        for kind,x,y,label in access:
            if view.covers(box(x-.1,y-.1,x+.1,y+.1)):
                px,py=xy(x,y)
                offset=-1 if y<0 else 1
                lift_offset=-230 if label=='Freight lift' else 60
                tx,ty=px+lift_offset,py+offset*74
                draw.line((px,py,tx,ty),fill=MUTED,width=2)
                draw.ellipse((tx-9,ty-9,tx+9,ty+9),fill=ORANGE if kind=='Lift' else CYAN)
                text(tx+14,ty,label,21,TEXT,True,'lm')
        px,py=xy(center,-30)
        draw.line((px,py,px,334),fill=MUTED,width=2)
        text(px,321,f'F{frame:02d}',28,CYAN,True,'mb')
        text(126,311,'AFT',28,TEXT,True)
        text(1794,311,'FORWARD',28,TEXT,True,'rt')
        text(960,375,'PORT',26,MUTED,True,'mt')
        text(960,1433,'STARBOARD',26,MUTED,True,'mt')
        line=round(10*scale)
        draw.line((120,1461,120+line,1461),fill=MUTED,width=3)
        text(120,1429,'10 m',24,MUTED)
        for index,(number,(_,name,*_)) in enumerate(entries):
            row,col=divmod(index,3)
            x,y=96+col*582,1524+row*46
            draw.rectangle((x,y+3,x+24,y+27),fill=COLORS[name])
            text(x+36,y,f'{number:02d}   {name}',27,TEXT,True)
        text(96,1660,'White ticks mark room entrances. Dark gaps mark breaks in the welded floor.',25,MUTED)
        return image

    for frame,entries in by_frame.items():
        save_png(render_frame(frame,entries),f'D10-F{frame:02d}.png',(1920,1700))
    print(f'Saved the Deck 10 master and {len(by_frame)} frame plans with {len(rooms)} rooms.')
