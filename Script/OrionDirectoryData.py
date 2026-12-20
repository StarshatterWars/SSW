"""Single source for the interactive map and printable sheets. Coordinates in metres."""
import json
from pathlib import Path
from OrionForwardDeckLayout import ENGINEERING_CATWALK_M

def engineering_route(deck):
    a,b,c,d,*_=ENGINEERING_CATWALK_M
    if deck==10:
        return ['Main Engineering / inspection gallery',-820,0,False], [
            [-844.5,-7],[-844.5,0],[-820,0],[b,0],[b,25],[a,25],[a,-25],[b,-25],[b,0]]
    return ['Engineering service stairs',-848,-47,False], [
        [-807,-47],[-848,-47],[-848,-7],[-844.5,-7]]

def enrich(directory, rooms, load):
    facilities=load('OrionDutyFacilities')
    aft=load('OrionD11Aft')
    sealed=load('OrionMachineRooms')
    for deck,plan in enumerate(directory,1):
        data=rooms[str(deck)]
        stops=plan['rooms']
        def reference(label,xy):
            stops.append([label,*xy,False])
        for area in data.get('named_areas',[]):
            if area.get('source')=='OrionShops' or area['id'] in {
                'Command-Gallery','Bridge','Fleet-Ops','Navigation','Operations','Launch','Transfer' if deck==13 else ''}:
                continue
            label=area['name']
            if deck==14 and area['id']=='Engineering':
                entry,plan['catwalk']=engineering_route(14)
                stops.append(entry)
                continue
            reference(label,area['center_xy_m'])
        for f in facilities:
            if deck==f['deck']:
                reference(f["type"]+'  '+f['id'],[x/100 for x in f['sill_cm'][:2]])
        if deck==3:
            reference('Command offices and briefing rooms (planned)',[-626.5,0])
            reference('Dorsal command passage',[-273.5,0])
        if deck==10:
            reference('Main Engineering / crew rest and coffee',[-827,12.5])
            entry,plan['catwalk']=engineering_route(10)
            stops.append(entry)
        if deck==11:
            for k,r in enumerate(aft['shops'],1):
                reference(r['type']+f'  F10-{k:02d}',r['center_m'])
        plan['corridors']=[r['outline'] for r in load('OrionDeckPlanCorridors')[str(deck)]]
        plan['outline'] += [h for r in load('OrionDeckPlanContours')[str(deck)] for h in r['holes']]
        if deck==12:
            for a,b,c,d in [(718,962,-104,104),(-626,-287,-374,-146),(-626,-287,146,374)]:
                plan['outline'].append([[a,c],[b,c],[b,d],[a,d],[a,c]])
        plan['bounds']=[r['bounds'] for r in data['rooms'] if r.get('bounds')]
        plan['sealed']=[r['bounds_m'] for r in sealed if r['deck']==deck]
        if deck==11:plan['sealed']+=aft['sealed_bounds_m']
        plan['sections']=[]
        if deck<=4:
            labels={1:['Gallery','Aft'],2:['Bridge','Aft','Passage'],3:['Operations','Aft','Passage'],4:['Navigation','Operations','Comms']}[deck]
            stations={1:[48,-700],2:[48,-700,-300],3:[38,-626,-273],4:[-550,-344,-28]}[deck]
        else:
            stations=[550,450,329,220,73,-39,-170,-325,-480,-650]
            if deck in (5,6,7):stations[5]=-64 if deck==6 else -19
            if deck>=10:stations[6:8]=[-110,-440]
            if deck==10:stations[0]=572
            labels=[f'F{i:02d}' for i in range(1,11)]
        keys=Path(__file__).resolve().parents[1]/'ArtSource/UI/DeckPlans'/f'D{deck:02d}-RoomKey.json'
        by_code={r['code']:r for r in json.loads(keys.read_text())} if keys.exists() else {}
        def key(label):
            return by_code.get(label.rsplit('  ',1)[-1],{})
        stops.sort(key=lambda s:key(s[0]).get('number',10000))
        members=[[] for _ in labels]
        for idx,(name,x,y,*_) in enumerate(stops):
            j=key(name)['frame']-1 if key(name) else min(range(len(labels)),key=lambda k:abs(stations[k]-x))
            members[j].append(idx)
        for title,x,ids in zip(labels,stations,members):
            xs=[x]+[stops[k][1] for k in ids]
            ys=[0]+[stops[k][2] for k in ids]
            if deck==10 and title=='F10':xs.append(ENGINEERING_CATWALK_M[0])
            plan['sections'].append([title,min(xs)-45,min(ys)-45,max(xs)+45,max(ys)+45,ids])
        for r in data['rooms']:
            assert sum(s[0].endswith('  '+r['code']) and s[1:3]==r['door'] for s in stops)==1,r['code']
        print(deck,len(stops),len(plan['bounds']),len(plan['sealed']))
