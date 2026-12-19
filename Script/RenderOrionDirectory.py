"""Render numbered master plans, matching wall plans and section diagrams from game data."""
import json, math, sys
from pathlib import Path
from functools import lru_cache
from PIL import Image, ImageDraw
from RenderOrionDeckPlans import ROOT, PALETTE, TITLES, ink, font, OUTPUT as WAY
from RenderOrionDeckPacks import OUTPUT, BG, PANEL, TEXT, MUTED, ROUTE, FOOTPRINT

plans=json.loads((ROOT/'Content/GameData/FlightDecks/OrionDirectory.json').read_text())
font=lru_cache(150)(font)
titles=list(TITLES)
titles[9]='Crew quarters and Main Engineering approach'
titles[10]='Flight operations, crew services and aft workshops'
titles[13]='Cargo, fighter parking and engineering service access'

def sheet(deck, section=None, wall=None):
    data=plans[deck-1]
    rooms=data['rooms']
    accent=PALETTE[(deck-1)//2]
    frame={i:s[0] for s in data['sections'] for i in s[-1]}
    assert sorted(i for s in data['sections'] for i in s[-1])==list(range(len(rooms)))
    ids=list(range(len(rooms))) if section is None else section[-1]
    ids=sorted(ids,key=lambda i:(list(s[0] for s in data['sections']).index(frame[i]),rooms[i][2],-rooms[i][1]))
    master=section is None
    W,H=(3840,2160) if master else (1920,1700)
    image=Image.new('RGB',(W,H),BG)
    pen=ImageDraw.Draw(image)
    def label(x,y,s,size,color=TEXT,bold=False,anchor='lt',width=3400):
        while font(size,bold).getlength(s)>width:size-=1
        assert size>=15,(s,size)
        pen.text((x,y),s,font=font(size,bold),fill=color,anchor=anchor)
    pen.rectangle((0,0,W,16),fill=accent)
    label(100,64,f'TCS CV6 ORION    /    DECK {deck:02d}',44,accent,True)
    label(96,130,titles[deck-1],78,TEXT,True,width=W-1060)
    header=(wall.upper()+' WALL' if wall else 'MASTER PLAN') if master else section[0].upper()
    label(W-104,70,header,51,accent,True,'rt')
    label(W-104,152,f'{len(ids)} LOCATIONS',34,MUTED,True,'rt')
    columns=min(5,max(2,math.ceil(len(ids)/20))) if master else (3 if len(ids)>32 else 2)
    rows=math.ceil(len(ids)/columns)
    height=(776 if rows>15 else 1000 if rows>9 else 1230) if master else (600 if rows>12 else 780)
    board=Image.new('RGB',((W-200),height),PANEL)
    draw=ImageDraw.Draw(board)
    coords=[p for line in data['outline'] for p in line]+[r[1:3] for r in rooms]+data.get('catwalk',[])
    xs,ys=zip(*coords)
    a,b,c,d=(min(xs)-38,min(ys)-28,max(xs)+38,max(ys)+28) if master else section[1:5]
    flip=-1 if wall=='Starboard' else 1
    scale=min((W-440)/(c-a),(height-110)/(d-b))
    def xy(x,y):
        return round((W-200)//2+flip*(x-(a+c)/2)*scale),round(height/2+(y-(b+d)/2)*scale)
    def line(points,color,w):
        if len(points)>1:draw.line([xy(*p) for p in points],fill=color,width=w)
    for loop in data['outline']:line(loop,accent,3)
    for key,color in [('bounds',(66,107,137)),('sealed',(74,78,83))]:
        for x,y,u,v in data[key]:
            l,t=xy(x,y);r,h=xy(u,v)
            draw.rectangle((min(l,r),min(t,h),max(l,r),max(t,h)),fill=color,outline=BG,width=1)
    for path in data['corridors']:line(path,ROUTE,2)
    if 'catwalk' in data:line(data['catwalk'],(255,187,86),5)
    for kind,x,y,_ in data['access']:
        u,v=xy(x,y)
        draw.rectangle((u-6,v-6,u+6,v+6),fill=TEXT)
    occupied=[]
    leaders=[]
    for i in ids:
        name,x,y,*flag=rooms[i]
        px,py=xy(x,y)
        assert 0<=px<(W-200) and 0<=py<height,(deck,name,px,py)
        for ring in range(36):
            found=False
            for dx in range(-ring,ring+1):
                for dy in (-1,1):
                    u=px+dx*53
                    v=py+(1 if y>=0 else -1)*dy*(ring-abs(dx))*36
                    if not (30<=u<W-230 and 22<=v<height-22):continue
                    if all(abs(u-l)>49 or abs(v-t)>33 for l,t in occupied):
                        found=True;break
                if found:break
            if found:break
        assert found
        occupied.append((u,v))
        leaders.append((px,py,u,v,i,flag))
    for px,py,u,v,i,flag in leaders:
        draw.line((px,py,u,v),fill=MUTED,width=2)
        draw.ellipse((px-3,py-3,px+3,py+3),fill=TEXT)
    for px,py,u,v,i,flag in leaders:
        draw.rounded_rectangle((u-23,v-15,u+23,v+15),6,fill=BG if flag else accent,outline=accent,width=2)
        draw.text((u,v),f'{i+1:02}',font=font(19,True),fill=TEXT if flag else BG,anchor='mm')
    image.paste(board,(100,288))
    label(100,242,'FORWARD' if flip<0 else 'AFT',27,MUTED,True)
    label(W-100,242,'AFT' if flip<0 else 'FORWARD',27,MUTED,True,'rt')
    label(W//2,242,'PORT',26,MUTED,True,'mt')
    label(W//2,300+height,'STARBOARD',26,MUTED,True,'mt')
    y0=height+362
    if not ids:label(100,y0,'No indexed entrances in this section',42,MUTED)
    pitch=min(76,(H-120-y0)//max(rows,1))
    colwidth=(W-200)//columns
    for pos,i in enumerate(ids):
        col,row=divmod(pos,rows)
        x=100+col*colwidth;y=y0+row*pitch
        name,u,v,*flag=rooms[i]
        pen.rectangle((x,y,x+colwidth-14,y+pitch-4),fill=PANEL if row%2==0 else (19,32,47))
        size=min(34,pitch-12)
        label(x+12,y+pitch//2-2,f'{i+1:02}',size,accent,True,'lm')
        if master:label(x+87,y+pitch//2-2,frame[i],min(size,24),MUTED,True,'lm',123)
        label(x+(218 if master else 83),y+pitch//2-2,name,size,MUTED if flag else TEXT,False,'lm',colwidth-(250 if master else 105))
    label(100,H-80,'Solid marker   /   Guidance available      ·      Outline   /   Reference only      ·      Grey   /   Sealed machinery',28 if master else 23,MUTED)
    if deck==10 and master:label(W-104,H-80,'PHASE 7A    /    3 m clear catwalk planned',28,(255,187,86),True,'rt')
    return image

if __name__=='__main__':
    for deck in (map(int,sys.argv[1:]) if len(sys.argv)>1 else range(1,15)):
        stem=f'D{deck:02d}'
        sheet(deck).save(OUTPUT/f'{stem}-Master.png')
        for side in ['Port','Starboard']:
            path=OUTPUT/f'{stem}-{side}Wall.png'
            sheet(deck,wall=side).save(path)
            (WAY/f'Orion_{path.name.replace("-","_")}').write_bytes(path.read_bytes())
        for s in plans[deck-1]['sections']:
            name=s[0] if deck>=5 else 'Section-'+s[0]
            sheet(deck,s).save(OUTPUT/f'{stem}-{name}.png')
        print(stem,flush=True)
