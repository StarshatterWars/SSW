"""Generate the installed frame and wall sheets from the ArtSource room index."""
import json,sys
from pathlib import Path
from PIL import Image,ImageDraw
import RenderOrionDeckPacks as p
import RenderOrionDeckPlans as w
from RenderOrionDeckPacks import BG,PANEL,TEXT,MUTED,ROUTE,ink,OUTPUT
src=w.OUTPUT
decks=json.loads((src/'OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
def frame_plan(i,f,station,local,context,mirror=1,wall=None):
    full=wall is not None
    size=(3840,2160) if full else (1920,1700)
    im=Image.new('RGB',size,BG)
    d=ImageDraw.Draw(im)
    color=p.PALETTE[(i-1)//2]
    d.rectangle((0,0,size[0],15),fill=color)
    ink(d,(80,56),f'ORION   /   DECK {i:02d}',42,color,True)
    title=wall.upper()+' WALL   /   ROOM DIRECTORY' if full else f'FRAME {f:02d}'
    ink(d,(78,121),title,77,TEXT,True)
    header='Room entrances' if full else ('Map reference only' if i>=12 else 'Cross passage')
    ink(d,(size[0]-80,82),header,34,MUTED,True,'rt')
    ink(d,(size[0]-80,145),w.TITLES[i-1],34,TEXT,True,'rt')
    width,height=(3680,770) if full else (1760,824)
    locations=[r['door'] for r in local]+[a['center_xy_m'] for a in context]
    xs=[station]+[a[0] for a in locations]
    cx=(min(xs)+max(xs))/2
    scale=min((width-218)/(max(xs)-min(xs)+64),(height-170)/(2*max([32]+[abs(a[1])+12 for a in locations])))
    def point(x,y):return round(width/2+mirror*(x-cx)*scale),round(height/2+y*scale)
    board=p.diagram((width,height),i,point,[],(cx-width/(2*scale),-height/(2*scale),cx+width/(2*scale),height/(2*scale)))
    pen=ImageDraw.Draw(board)
    if not full:
        x,_=point(station,0)
        for y in range(65,height-65,22):pen.line((x,y,x,y+10),fill=MUTED,width=2)
    for r in local:
        if (i in (10,11) or r.get('sublevel') or r.get('source') in ('OrionRecreation','OrionEVA')) and r.get('bounds'):
            a,b,c,e=r['bounds']
            pen.rectangle((*point(a if mirror>0 else c,b),*point(c if mirror>0 else a,e)),outline=color,width=2)
    entries=[(r['number'],r['code'],r['name'],r['door']) for r in local]
    entries.extend((a['id'][:1]+str(k+1),'AREA',a['name'],a['center_xy_m']) for k,a in enumerate(context))
    for side in (-1,1):
        group=sorted([e for e in entries if (-1 if e[3][1]<0 else 1)==side],key=lambda e:point(*e[3])[0])
        for j,(n,code,name,pos) in enumerate(group):
            x,y=point(*pos)
            tx=int(70+(width-140)*(j+.5)/len(group))
            ty=61 if side<0 else height-61
            pen.line((x,y,tx,ty),fill=MUTED,width=2)
            pen.ellipse((x-5,y-5,x+5,y+5),fill=TEXT)
            pen.ellipse((tx-24,ty-24,tx+24,ty+24),fill=color if code!='AREA' else ROUTE)
            ink(pen,(tx,ty),str(n),23,BG,True,'mm')
    for x,word in [(15,'AFT' if mirror>0 else 'FORWARD'),(width-15,'FORWARD' if mirror>0 else 'AFT')]:
        ink(pen,(x,height//2-65),word,21,TEXT,True,'lt' if x==15 else 'rt')
    ink(pen,(width//2,8),'PORT',20,MUTED,True,'mt')
    ink(pen,(width//2,height-8),'STARBOARD',20,MUTED,True,'mb')
    im.paste(board,(80,242))
    cols=4 if full else 2
    dy=min(72 if not full else 74, (size[1]-height-385)//max(1,((len(entries)+cols-1)//cols)))
    for j,(n,code,name,pos) in enumerate(entries):
        row,col=divmod(j,cols)
        x=80+col*((size[0]-160)//cols)
        y=height+285+row*dy
        ink(d,(x,y),str(n),30,color,True)
        ink(d,(x+68,y),code,26,MUTED)
        ink(d,(x+325,y),name,28,TEXT,True)
    if not entries:
        ink(d,(80,1175),'No indexed room entrances in this section',39,TEXT,True)
    ink(d,(80,size[1]-75),'White dots mark entrances or area centers. Cyan shows circulation and transfer routes.',27,MUTED)
    return im

def generate(i):
    deck=decks[str(i)]
    stations=list(p.FRAMES)
    if i>=10:stations[6:8]=[-110,-440]
    if i==10:stations[0]=572
    for j,x in p.REROUTES.get(i,{}).items():stations[j-1]=x
    def frame(x):return min(range(10),key=lambda f:abs(stations[f]-x))+1
    rows=[dict(r) for r in deck['rooms'] if r.get('door') and (r.get('authored_room_actors') or r.get('sublevel'))]
    for r in rows:
        r['frame']=int(r['code'][5:7]) if i==10 else frame(r['door'][0])
        if r.get('shared_entry'):r['name']+=' via F08 port'
        if 'galley' in r:r['name']+=' + galley'
    rows.sort(key=lambda r:(r['frame'],r['side'],-r['door'][0]))
    for n,r in enumerate(rows,1):r['number']=n
    key=[dict(number=r['number'],frame=r['frame'],code=r['code'],room_type=r['name'],door=r['door']) for r in rows]
    (OUTPUT/f'D{i:02d}-RoomKey.json').write_text(json.dumps(key,indent=2)+'\n')
    for f,station in enumerate(stations,1):
        local=[r for r in rows if r['frame']==f]
        context=[a for a in deck.get('named_areas',[]) if a.get('center_xy_m') and frame(a['center_xy_m'][0])==f] if i>=12 else []
        p.save(frame_plan(i,f,station,local,context),f'D{i:02d}-F{f:02d}.png')
    if i in (5,6,7,8,9):p.save(p.master(i),f'D{i:02d}-Master.png')
    if i<=10:
        for side in ('Port','Starboard'):
            wall=frame_plan(i,0,0,rows,[],1 if side=='Port' else -1,side)
            p.save(wall,f'D{i:02d}-{side}Wall.png')
            wall.save(src/f'Orion_D{i:02d}_{side}Wall.png',optimize=True)
    if i==11:
        p.save(p.master(i),'D11-Master.png')
        for side in ('Port','Starboard'):
            wall=frame_plan(i,0,0,rows,[],1 if side=='Port' else -1,side)
            p.save(wall,f'D11-Numbered-{side}.png')
            p.save(wall,f'D11-{side}Wall.png')
            w.draw_plan(i,side).save(src/f'Orion_D11_{side}Wall.png',optimize=True)
    print(i,len(rows),flush=True)
if __name__=='__main__':
    for deck in map(int,sys.argv[1:] or range(6,15)):generate(deck)
