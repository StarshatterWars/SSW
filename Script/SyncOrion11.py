"""Reconcile Deck 11 from SurveyOrionPlans. Keep blueprint construction recipes intact."""
from pathlib import Path
from collections import Counter
import json,runpy
root=Path(__file__).resolve().parents[1]
src=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
def read(p):return json.loads(p.read_text(encoding='utf-8'))
index=src/'OrionRoomIndex.json'
doc=read(index)
deck=doc['decks']['11']
actors=deck['authored_room_actors']
rows=[p for p in read(root/'Saved/OrionAllSurvey.json') if abs(p[3]+234)<150]
panels=read(root/'Saved/Orion11Panels.json')
doors=[p[:2] for p in read(root/'Saved/Orion11Doors.json')]
assert len(actors)==len(rows)==53
rooms=[r for r in deck['rooms'] if r['source']=='OrionD11ApprovedRooms']
assert len(rooms)==32
for a in actors:
    label=a['label']
    x,y,z=a['origin_cm']
    row,=[p for p in rows if abs(p[1]-x)+abs(p[2]-y)<2]
    a['section']=row[5]
    a['contents']=[dict(asset=k,count=n) for k,n in sorted(Counter(row[-1]).items())]
    x/=100
    y/=100
    side=1 if y>0 else -1
    if label.startswith('D11-F'):
        tag,name=label.split(' / ')[0].split(' ',1)
        r,=[v for v in rooms if v['code'].startswith(tag+'-') and v['bounds'][0]<=x<=v['bounds'][2]]
        approx=r['door']
        door,=[d for d in doors if abs(d[0]-approx[0])<1 and abs(d[1]-approx[1])<2]
        if tag=='D11-F07-P' and x<-110:name='Ship Store'
        if tag.startswith('D11-F08'):
            r['bounds'][1],r['bounds'][3]=sorted([side*4,side*17.84])
        if tag.startswith('D11-F07'):
            r['bounds'][1],r['bounds'][3]=sorted([side*10.2,side*18.8])
    else:
        if ' / ' in label:
            code,name=label.split(' / ')
            name=name.title()
        elif 'quarters' in label:
            name,code=label.rsplit(' ',1)
        else:
            assert label=='Deck 11 relocated officers mess'
            name,code='Officers mess','11-P-OM01'
        door=panels[code]
        r=dict(code=code,side=side,source='OrionDoorPanel',loose_contents=[],template_candidates=[a['template_id']])
        rooms.append(r)
    r.update(name=name,door=door,plan_status='installed',inventory_status='authored_room_match',authored_room_actors=[a['actor']])
assert len(set(tuple(r['door']) for r in rooms))==len(rooms)==53
assert len(set(r['authored_room_actors'][0] for r in rooms))==53
deck['rooms']=rooms
deck['status']='partial_fit_out'
index.write_text(json.dumps(doc,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
runpy.run_path(str(root/'Script/BuildOrionWayfinding.py'))
