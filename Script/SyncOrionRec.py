"""Match live GROPOS sublevels and the five forward-window entrances per side."""
import json,runpy
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionRoomIndex.json'
doc=json.loads(p.read_text(encoding='utf8'))
D=doc['decks']
def bays(deck):
    return ['Games arcade','Fleet bar','Billiards','Card casino','Crew lounge'] if deck==8 else ['Crew lounge','Billiards','Games arcade','Fleet bar','Card casino']
def update():
    d=D['7']
    old={'D07-P-01','D07-S-02','D07-P-61','D07-S-62'}
    d['rooms']=[r for r in d['rooms'] if r['code'] not in old]
    d['authored_room_actors']=[a for a in d['authored_room_actors'] if a['actor'] not in ('BP_OrionDeck11Training_C_32','BP_OrionDeck11Training_C_33')]
    for side,letter,suffix in [(-1,'P',''),(1,'S','Starboard')]:
        path='/Game/Orion/Rooms/OrionDeck07Gropos'+suffix+'Review'
        for j,(name,x1,x2,door) in enumerate([('Weapons Center',-745,-718,-727),('Obstacle Course',-718,-709,-713.5)]):
            code=f'D07-{letter}-{(1 if side<0 else 2)+60*j:02d}'
            d['rooms'].append(dict(code=code,name='GROPOS '+name,side=side,door=[door,side*3],
                bounds=[x1,min(3*side,27*side),x2,max(3*side,27*side)],source='Deck07GroposMaps',
                sublevel=path,origin_cm=[-73750,1500*side,3800],entrance_label=name.upper(),plan_status='installed'))
    for i in (8,9):
        d=D[str(i)]
        d['rooms']=[r for r in d['rooms'] if '-REC-' not in r['code']]
        for side,letter in [(-1,'P'),(1,'S')]:
            for j,name in enumerate(bays(i)):
                x=480+32*j
                key='D%02d-REC-%s'%(i,letter)
                if name!='Games arcade':key+=str(j+1)
                actor='BP_OrionRecLounge_C_'+str((i-8)*2+int(side>0)) if name=='Games arcade' else key
                d['rooms'].append(dict(code=key,name=name,side=side,door=[x,side*179],
                    bounds=[x-16,min(179*side,195*side),x+16,max(179*side,195*side)],
                    source='OrionRecreation',authored_room_actors=[actor],plan_status='installed'))
    report=root/'Saved/RecInventory.json'
    if report.exists():
        for i in (8,9):
            d=D[str(i)]
            d['authored_room_actors']=[a for a in d['authored_room_actors'] if '-REC-' not in a['actor']]
            d['authored_room_actors'].extend(a for a in json.loads(report.read_text()) if a['actor'].startswith(f'D{i:02d}'))
    shops=root/'Saved/ShopInventory.json'
    if shops.exists():
        areas=D['14']['named_areas']
        areas[:]=[a for a in areas if a.get('source')!='OrionShops']
        for side,label in [(-1,'Port'),(1,'Starboard')]:
            for key,x,w,title in [('parking',10,240,'fighter parking'),('maintenance',237.5,215,'fighter workshop'),('machine',454,218,'machine shop')]:
                areas.append(dict(id=label+key,source='OrionShops',name=label+' '+title,center_xy_m=[x,side*59],
                    door=[x,side*34],floor_z_cm=-5500,review_size_m=[w,50],
                    islands=[r for r in json.loads(shops.read_text()) if r[0]==key and r[2]*side>0]))
    p.write_text(json.dumps(doc,indent=2,ensure_ascii=False)+'\n',encoding='utf8')
    runpy.run_path(str(root/'Script/BuildOrionWayfinding.py'))
if __name__=='__main__':update()
