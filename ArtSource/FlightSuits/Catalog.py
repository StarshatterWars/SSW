"""Generate explicit UE soft paths without modifying the live pawn class."""
from pathlib import Path
import json
root=Path(__file__).resolve().parent
records=json.loads((root/'Uniforms/Wardrobe.json').read_text())
def soft(n):
    return '/Game/OrionWardrobe/FlightSuits/'+n+'.'+n if n else ''
for size in ['Pilot','Zuri']:
    for faction in ['Alliance','Marakan']:
        name=f'{faction}_{size}_Flight'
        records.append(dict(name=name,role='Flight',faction=faction,body=size,bridgeOnly=False,mesh='SKM_'+name,boots='SKM_'+size+'_Boots',gloves='SKM_'+size+'_Gloves'))
for r in records:
    r['material']=soft('MI_'+r['name'])
    prefix='Marakan_' if r['faction']=='Marakan' else ''
    r['helmet']=soft('SM_'+prefix+r['body']+'_PressureHelmet') if r['gloves'] else ''
    for k in ['mesh','boots','gloves']:r[k]=soft(r[k])
assert len(set(r['name'] for r in records))==64
(root/'Wardrobe.json').write_text(json.dumps(records,indent=2)+'\n')
