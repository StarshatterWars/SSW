"""After running FitOrionLowerServices in Unreal, sync its room inventory and export both sets of plans."""
from collections import Counter
import json
from pathlib import Path
import runpy
import RenderOrionDeckPlans as walls
import RenderOrionDeckPacks as packs

root=walls.ROOT
snapshot=json.loads((root/'Saved/OrionLowerRooms.json').read_text())
index=walls.OUTPUT/'OrionRoomIndex.json'
document=json.loads(index.read_text())
assert len(snapshot)==32
for i in (12,13,14):
    deck=document['decks'][str(i)]
    deck['status']='partial_fit_out'
    rooms={r['code']:r for r in deck['rooms']}
    actors={a['actor']:a for a in deck['authored_room_actors']}
    for spec in packs.PLACEMENTS[str(i)]['rooms']:
        code=spec['code']
        entry=snapshot[code]
        assert entry['origin_cm'][:2]==[v*100 for v in spec['door']]
        cls=entry['room_class']
        template='Orion.Room.'+cls.split('.')[-1].removeprefix('BP_Orion').removesuffix('_C')
        if code not in rooms:
            # Fixed runtime placements have no persistent level actor name.
            identity='layout/'+code
            rooms[code]=dict(source='OrionDeckPackPlacement',authored_room_actors=[identity],
                loose_contents=[],inventory_status='fixed_layout_match',template_candidates=[template])
            actors[identity]=dict(actor=identity,label=code+' furnishings',folder='Orion lower deck infill/Deck '+str(i),template_id=template)
        room=rooms[code]
        room.update(spec)
        actor=actors[room['authored_room_actors'][0]]
        actor.update(origin_cm=entry['origin_cm'],section=entry['section'],contents=[
            dict(asset=asset,count=n) for asset,n in sorted(Counter(entry['contents']).items())])
        actor['class']=cls
    deck['rooms']=list(rooms.values())
    deck['authored_room_actors']=list(actors.values())
index.write_text(json.dumps(document,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
runpy.run_path(str(root/'Script/BuildOrionWayfinding.py'))
directory=json.loads((root/'Content/GameData/FlightDecks/OrionDirectory.json').read_text())
for i in (12,13,14):
    for r in packs.PLACEMENTS[str(i)]['rooms']:
        assert sum(a[0].endswith(r['code']) and a[1:3]==r['door'] for a in directory[i-1]['rooms'])==1
    for wall in ('Port','Starboard'):
        walls.draw_plan(i,wall).save(walls.OUTPUT/f'Orion_D{i:02d}_{wall}Wall.png',optimize=True)
packs.DECKS=(12,13,14)
packs.main()
# Restore numbered masters and wall sheets after generating specialist bay details.
import subprocess, sys
subprocess.run([sys.executable,'-B',str(root/'Script/RenderOrionDirectory.py'),'12','13','14'],check=True)
