"""After FitOrionInteriors, refresh the inventory and serving spaces in ArtSource."""
from pathlib import Path
import json,runpy
root=Path(__file__).resolve().parents[1]
p=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionRoomIndex.json'
doc=json.loads(p.read_text(encoding='utf8'))
rooms={r['code']:r for r in json.loads((root/'Saved/OrionFit.json').read_text())}
for i in range(6,15):
    deck=doc['decks'][str(i)]
    actors={a['actor']:a for a in deck['authored_room_actors']}
    for r in deck['rooms']:
        if r['code']=='11-P-OM01':
            r['panel_location']=[-433.11,-3.08]
            r['door']=next(v['door'] for v in deck['rooms'] if v['code']=='D11-F08-P-23')
            r['shared_entry']='D11-F08-P-23'
        fit=rooms.get(r['code'])
        if not fit:continue
        a=actors[r['authored_room_actors'][0]]
        a['contents']=[dict(asset=k,count=v) for k,v in sorted(fit['contents'].items())]
        a['section']=fit['section']
        if r['name'].endswith(' Squadron Bar'):
            squadron=r['name'].split()[0]
            r['bulkhead']=dict(text='HOME OF THE '+squadron.upper(),decal='/Game/Models/Orion/Squadrons/M_Orion'+squadron)
        if 'SM_OrionGalleySink' in fit['meshes']:
            r['galley']=dict(partitioned=True,staff_opening_cm=145,
                serving_lines=1,drinks=fit['meshes']['SM_OrionMessDrinkStation'],coffee=fit['meshes']['SM_OrionCoffeeStation'],waste=1,returns=1,
                tables=fit['meshes'].get('SM_OrionEnlistedTable',fit['meshes'].get('SM_OrionMessTable')),chairs=fit['meshes']['SM_OrionMessSeat'])
p.write_text(json.dumps(doc,indent=2,ensure_ascii=False)+'\n',encoding='utf8')
runpy.run_path(str(root/'Script/BuildOrionWayfinding.py'))
