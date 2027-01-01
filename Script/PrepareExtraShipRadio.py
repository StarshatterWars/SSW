import csv,json,re
from pathlib import Path
from collections import defaultdict
vox=Path("ArtSource/Audio/Vox")
sheets=vox/'RecordingBatch'
data=Path('Content/GameData')
def key(s):
    return re.sub('[^a-z0-9]','',s.casefold()).replace('schwartzkopf','schwarzkopf').replace('suntzu','suntsu')
def read(p):
    return json.loads(p.read_text(encoding='utf-8-sig'))
def sheet(p):
    with p.open(encoding='utf-8-sig',newline='') as f: return list(csv.DictReader(f))
refs=defaultdict(set)
# Index references in ShipNamesExtraSources.md. Keep all assignments for reused names.
for n,c,r in [
    ('Acheron', 'Omega', 'Spike'),
    ('Achilles', 'Omega', 'Sourcebook'),
    ('Aegean', 'Hyperion', 'Spike'),
    ('Agamemnon', 'Omega', 'RPG'),
    ('Agamemnon', 'Omega', 'Sourcebook'),
    ('Agamemnon', 'Omega', 'Spike'),
    ('Agrippa', 'Omega', 'Sourcebook'),
    ('Agrippa', 'Omega', 'Spike'),
    ('Alexander', 'Omega', 'Sourcebook'),
    ('Alexander', 'Omega', 'Spike'),
    ('Amundsen', 'Hyperion', 'Sourcebook'),
    ('Amundsen', 'Hyperion', 'Spike'),
    ('Apollo', 'Omega', 'Sourcebook'),
    ('Apollo', 'Omega', 'Spike'),
    ('Ares', 'Nova', 'Sourcebook'),
    ('Athena', 'Nova', 'Sourcebook'),
    ('Atreus', 'Nova', 'Sourcebook'),
    ('Cadmus', 'Omega', 'Sourcebook'),
    ('Cadmus', 'Omega', 'Spike'),
    ('Caesar', 'Nova', 'Sourcebook'),
    ('Castor', 'Nova', 'RPG'),
    ('Cerberus', 'Omega', 'Spike'),
    ('Charon', 'Omega', 'Sourcebook'),
    ('Charon', 'Omega', 'Spike'),
    ('Charybdis', 'Omega', 'Sourcebook'),
    ('Churchill', 'Omega', 'RPG'),
    ('Churchill', 'Omega', 'Sourcebook'),
    ('Churchill', 'Omega', 'Spike'),
    ('Clarkstown', 'Hyperion', 'Sourcebook'),
    ('Clarkstown', 'Hyperion', 'Spike'),
    ('Coeus', 'Hyperion', 'Sourcebook'),
    ('Cronus', 'Hyperion', 'Sourcebook'),
    ('Cygnus', 'Hyperion', 'Sourcebook'),
    ('Daedalus', 'Nova', 'Sourcebook'),
    ('Damocles', 'Hyperion', 'Powers'),
    ('Damocles', 'Omega', 'Sourcebook'),
    ('Damocles', 'Omega', 'Spike'),
    ('De Gaulle', 'Hyperion', 'Sourcebook'),
    ('Deimos', 'Hyperion', 'Sourcebook'),
    ('Delphi', 'Omega', 'Sourcebook'),
    ('Delphi', 'Omega', 'Spike'),
    ('Eurystheus', 'Nova', 'RPG'),
    ('Excalibur', 'Omega', 'Spike'),
    ('Furies', 'Omega', 'Sourcebook'),
    ('Furies', 'Omega', 'Spike'),
    ('Gorgons', 'Omega', 'Sourcebook'),
    ('Hades', 'Nova', 'Sourcebook'),
    ('Hamato', 'Omega', 'Sourcebook'),
    ('Hannibal', 'Hyperion', 'RPG'),
    ('Harpies', 'Nova', 'Sourcebook'),
    ('Hecate', 'Nova', 'Sourcebook'),
    ('Heracles', 'Omega', 'Sourcebook'),
    ('Heracles', 'Omega', 'Spike'),
    ('Hermes', 'Hyperion', 'Sourcebook'),
    ('Hermes', 'Omega', 'Spike'),
    ('Hydra', 'Omega', 'Sourcebook'),
    ('Hydra', 'Omega', 'Spike'),
    ('Hyperion', 'Hyperion', 'RPG'),
    ('Hyperion', 'Hyperion', 'Sourcebook'),
    ('Hyperion', 'Hyperion', 'Spike'),
    ('Iapetus', 'Hyperion', 'Sourcebook'),
    ('Juno', 'Omega', 'Sourcebook'),
    ('Juno', 'Omega', 'Spike'),
    ('Lexington', 'Hyperion', 'RPG'),
    ('Lexington', 'Nova', 'Sourcebook'),
    ('Maenads', 'Nova', 'Sourcebook'),
    ('Medusa', 'Omega', 'Spike'),
    ('Midway', 'Omega', 'Sourcebook'),
    ('Moore', 'Hyperion', 'RPG'),
    ('Nemesis', 'Omega', 'Sourcebook'),
    ('Nemesis', 'Omega', 'Spike'),
    ('Nereus', 'Nova', 'Sourcebook'),
    ('Nimrod', 'Omega', 'Sourcebook'),
    ('Nimrod', 'Omega', 'Spike'),
    ('Nova', 'Nova', 'Sourcebook'),
    ('Odysseus', 'Omega', 'Sourcebook'),
    ('Olympic', 'Omega', 'Spike'),
    ('Olympus', 'Omega', 'Sourcebook'),
    ('Orion', 'Omega', 'Sourcebook'),
    ('Orion', 'Omega', 'Spike'),
    ('Pandora', 'Nova', 'Sourcebook'),
    ('Pegasus', 'Nova', 'Sourcebook'),
    ('Persephone', 'Hyperion', 'RPG'),
    ('Phobos', 'Hyperion', 'Sourcebook'),
    ('Pollux', 'Nova', 'RPG'),
    ('Pollux', 'Omega', 'Sourcebook'),
    ('Pollux', 'Omega', 'Spike'),
    ('Pournelle', 'Omega', 'Sourcebook'),
    ('Pournelle', 'Omega', 'Spike'),
    ('Prometheus', 'Hyperion', 'Spike'),
    ('Prometheus', 'Nova', 'Sourcebook'),
    ('Rhea', 'Hyperion', 'Sourcebook'),
    ('Roanoke', 'Omega', 'RPG'),
    ('Roanoke', 'Omega', 'Sourcebook'),
    ('Roanoke', 'Omega', 'Spike'),
    ('Roosevelt', 'Hyperion', 'Sourcebook'),
    ('Schwarzkopf', 'Nova', 'RPG'),
    ('Schwarzkopf', 'Nova', 'Spike'),
    ('Sibyl', 'Nova', 'Sourcebook'),
    ('Sophocles', 'Nova', 'Sourcebook'),
    ('Styx', 'Nova', 'Sourcebook'),
    ('Sun Tsu', 'Nova', 'Sourcebook'),
    ('Talos', 'Omega', 'Spike'),
    ('Thanatos', 'Nova', 'Sourcebook'),
    ('Themis', 'Hyperion', 'Sourcebook'),
    ('Theseus', 'Omega', 'Spike'),
    ('Tigerclaw', 'Omega', 'RPG'),
    ('Titan', 'Nova', 'Sourcebook'),
    ('Triton', 'Nova', 'Sourcebook'),
    ('Uranus', 'Hyperion', 'Sourcebook'),
    ('Vesta', 'Omega', 'Sourcebook'),
    ('Vesta', 'Omega', 'Spike'),
    ('Yeager', 'Omega', 'Sourcebook'),
    ('Zalmoxis', 'Nova', 'Sourcebook'),
    ('Zethus', 'Omega', 'Sourcebook'),
    ('Zeus', 'Hyperion', 'Sourcebook'),
    ('Zeus', 'Omega', 'Spike'),
]:
    refs[n].add(c+' / '+r)
roster={key(u.get('UnitName','')) for p in (data/'Campaigns/OOB').glob('*.json') for g in read(p) for u in g.get('Unit',[])}
design={key(x['ShipName']) for x in read(data/'Ships/ships.json')}
takes=[{key(x['Spoken']) for x in sheet(sheets/f'Radio-{i:02}.csv')} for i in range(1,17)]
mission=set()
for subdir in ['Campaigns','Missions','Ships']:
    for p in (data/subdir).rglob('*.json'):
        text=p.read_text(encoding='utf-8-sig',errors='replace')
        mission.update(key(n) for n in re.findall(r'"(?:UnitName|ShipName|Ship_Name|ship_name|Unit_Name|VesselName|ship|vessel)"\s*:\s*"([^"]+)"',text,re.I))
assets={key(p.stem) for p in Path('Content/Audio/Vox/Pilots').glob('*/*.uasset')}
def reason(n):
    if key(n) in roster:return 'Roster'
    if key(n) in design:return 'Design'
    if key(n) in mission:return 'Authored ship'
    if key(n) in assets or any(key(n) in s for s in takes):return 'Existing voice'
    return 'Add'
names=sorted(n for n in refs if reason(n)=='Add')
print(len(refs),len(names),names)
print('skipped',sorted(n for n in refs if reason(n)!='Add'))

import io
def emit(path,text):
    if path.exists():
        if path.read_text(encoding='utf-8-sig')!=text:raise ValueError(path)
    else:path.write_text(text,encoding='utf-8')
def table(file,rows):
    buf=io.StringIO()
    csv.writer(buf,lineterminator='\n').writerows(rows)
    emit(sheets/file,buf.getvalue())
table('ShipNamesExtraAudit.csv',[['Name','Class and source','Decision']]+[[n,' | '.join(sorted(refs[n])),reason(n)] for n in sorted(refs)])
rows=[['Bank','MetaHuman','Audiate','Line','Say','WAV','UE asset']]
text='\n\n'.join(n+'.' for n in names)+'\n'
out=vox/'Audiate'
for c in sheet(sheets/'Casting.csv'):
    b=c['Bank']
    for i,n in enumerate(names,1):
        k=n.lower().replace(' ','_')
        rows.append([b,c['MetaHuman'],c['Audiate voice'],i,n+'.',k+'.wav',f'/Game/Audio/Vox/Pilots/{b}/{k}.{k}'])
    emit(out/b/'Session/ShipNamesExtra.txt',text)
assert len(set(row[-1] for row in rows[1:]))==len(names)*16
table('ShipNamesExtra.csv',rows)
emit(out/'RecordingRuns/ShipNamesExtra.txt',text)
print(len(rows)-1,'extra ship takes')
