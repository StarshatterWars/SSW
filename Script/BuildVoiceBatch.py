"""Build Audiate sheets from the shipped radio index and authored SSW data. No saves."""
import csv, json, re, sys
from collections import defaultdict
from pathlib import Path

root = Path(__file__).resolve().parents[1]
game = root/'Source/StarshatterWars/Game'
data = root/'Content/GameData'
audio = root/'ArtSource/Audio'
out = audio/'Vox/RecordingBatch'
out.mkdir(exist_ok=True)

def read(p):
    return json.loads(p.read_text(encoding='utf-8-sig'))

def sheet(name, header, rows):
    with (out/(name+'.csv')).open('w', encoding='utf-8-sig', newline='') as f:
        csv.writer(f,lineterminator='\n').writerows([header,*rows])

def key(s):
    return re.sub('[^a-z0-9]','_',s.lower()).replace('wave_off___runway_is_closed','wave_off_-_runway_is_closed')

# One dry ground service voice for every faction. Keys match AirfieldATIS.h.
atis = {w.lower():w for w in "Alpha Bravo Charlie Delta Echo Foxtrot Golf Hotel India Juliett Kilo Lima Mike November Oscar Papa Quebec Romeo Sierra Tango Uniform Victor Whiskey Xray Yankee Zulu".split()}
atis["xray"]="X-ray"
atis.update({"digit_"+str(i):v for i,v in enumerate("zero one two tree four fife six seven eight niner".split())})
atis.update({v:v for v in "wind calm at knots visibility mile miles thunderstorm fog snow dust rain ceiling thousand hundred few scattered broken overcast temperature minus unavailable altimeter hectopascals runway left right".split()})
atis.update(airfield_information="Information", zulu_time="Zulu", heavy_rain="Heavy rain",
            sky_clear="Sky clear",dew_point="Dew point",altimeter_unavailable="Altimeter unavailable",
            in_use="In use",advise="Advise on initial contact you have information")
sites = {r['name'] for r in read(data/'Galaxy/terrain_regions.json')['regions']}
sites.update(['Janek','Foothill','Tiger','Radix','Radix Station','Telmera Starport','Lovo Control'])
for name in sorted(sites):
    atis['site_'+key(name)]=name
sheet('ATIS',['Clip','Shared voice','Audiate text','Unreal package'],
      [(k,'Florence',v,'/Game/Audio/ATIS/'+k) for k,v in atis.items()])

names, refs = {}, defaultdict(set)
def add(s, group):
    if not s or s.strip().lower() in ('player','none','unknown','unnamed'): return
    s=s.strip()
    k=key(s)
    if k in names and names[k].lower()!=s.lower():
        raise ValueError((s,names[k]))
    names[k]=s
    refs[k].add(group)

squadrons=[]
for p in sorted((data/'Campaigns/OOB').glob('*.json')):
    for g in read(p):
        if 'SQUADRON' in g['Type']:
            add(g['Name'],'Squadron')
            squadrons.append([p.stem,g['Type'],g['Id'],g['Name'],key(g['Name'])])
        for u in g.get('Unit',[]):
            if not u.get('UnitDesign','').startswith('Hulk-') and u.get('UnitClass','').lower() in ('destroyer','carrier','cruiser','freighter','frigate','lca','attack','fighter','station','starbase'):
                add(u['UnitName'],'Roster '+u['UnitClass'])
assert all(row[-1] in names for row in squadrons)
sheet('Squadrons',['Navy','Type','Number','Name','Key'],squadrons)
calls=[]
catalog=(game.parent/'Player/Callsign.cpp').read_text()
for side,body in re.findall(r'(\w+)_catalog\[32\]\[16\]\s*=\s*\{(.*?)\}',catalog,re.S):
    for call in re.findall(r'"([^"]+)"',body):
        add(call,'Built-in')
        calls.append([side,call,key(call)])
assert len(calls)==160
sheet('Callsigns',['Catalog','Callsign','Key'],calls)

def walk(node):
    if isinstance(node,list):
        for x in node: walk(x)
    elif isinstance(node,dict):
        for k,v in node.items():
            if k.lower()=='callsign' and isinstance(v,str): add(v,'Pilot')
            else: walk(v)
for f in ['orion_pilot_roster','OrionCommandRoster']:
    walk(read(data/f'Ships/{f}.json'))
for p in sorted((data/'Campaigns').glob('0*/Templates/*.json')): walk(read(p))
for file in sorted((data/'Campaigns/OOB').glob('*.json')):
    for g in read(file):
        for u in g.get('Unit',[]):
            if u.get('UnitDesign','').startswith('Hulk-'): add(u['UnitName'],'Wreck')
for group in read(data/'Campaigns/FleetShuttleNames.json').values():
    for s in group: add(s,'Shuttle')
for group in read(data/'Ships/generated_ship_names.json').values():
    for s in group: add(s,'Freight word')
for term in ['This is','Flight','Leader',*map(str,range(1,9))]: add(term,'Link')
scripts=[]
for file,fields in [('Docs/Alpha/FlightSchool-Retakes.csv',['Take','Faction','Scene','Audiate script']),
                    ('Docs/Alpha/Phase8-Audiate.csv',['Take','Voice guide','Mission','Spoken text']),
                    ('ArtSource/Audio/TransferStationRadio.csv',['ClipId','Station','Sector','Text'])]:
    with (root/file).open(encoding='utf-8-sig',newline='') as f:
        for row in csv.DictReader(f):
            scripts.append([file,*(row[x] for x in fields),row.get('Direction','')])
for job in read(data/'Agents/dynamic_jobs.json')['Jobs']:
    if job.get('Briefing'):
        scripts.append(['dynamic_jobs.json',job['Id'],'Agent',job['Title'],job['Briefing'],'Review against existing briefings'])
sheet('Scripts',['Source','Take','Voice or faction','Scene','Script','Direction'],scripts)
pa=[]
for cue,line in read(audio/'StationPA/Carrier.json').items():
    pa.append(['10',cue,line,'Trainer' if cue.startswith('School') else 'Carrier','/Game/Audio/Announcements/Carrier/'+cue])
for place,voice in [('Orion','Alice'),('Manticore','Mark'),('GroundBase','Florence')]:
    for n,line in enumerate(read(audio/'StationPA/Announcements.json')[place],1):
        pa.append([voice,f'Routine_{n:02}',line,place,f'/Game/Audio/Announcements/{place}/Routine_{n:02}'])
    if place!='GroundBase':
        for cue,line in read(audio/'StationPA/Navigation.json').items():
            pa.append([voice,cue,line,place,f'/Game/Audio/Announcements/{place}/{cue}'])
sheet('PA',['Voice','Clip','Script','Setting','Destination'],pa)
review=[]
craft={x['ShipName'].lower() for x in read(data/'Ships/ships.json') if x['ShipClass'].lower() in ('carrier','destroyer','frigate','cruiser','freighter','lca','fighter','attack','station','starbase','transport')}
for p in sorted((data/'Campaigns').glob('**/Scenes/*.json')):
    scene=read(p)
    for el in scene.get('element',[]):
        if el.get('design','').lower() in craft and el.get('name') and not el['name'].startswith('$'):
            add(el['name'],'Scene')
    if scene.get('briefingVoiceOver'):
        review.append([p.relative_to(data).as_posix(),'Briefing','',scene['briefingVoiceOver']])
    for n,e in enumerate(scene.get('event',[])):
        phrase=e.get('eventCaption') or e.get('eventMessage')
        if phrase: review.append([p.relative_to(data).as_posix(),n,e.get('eventSound'),phrase])
sheet('SceneReview',['Scene','Event index','Sound','Check wording before recording'],review)
index={}
for bank,k,path in re.findall(r'TEXT\("(\d+)\|([^"]+)"\), TEXT\("([^"]+)"\)',(game/'RadioAudioAssets.inl').read_text()):
    index[int(bank),k]=path
assert len(index)>2800

catalog_text=(data/'Content/content.txt').read_text(encoding='cp1252',errors='replace')
vocab=dict(re.findall(r'(?im)^vox\.([^=\r\n]+?)\s*=[ \t]*(.*)$',catalog_text))
for k,phrase in vocab.items():
    if k.startswith('misc.'): continue
    k=k.strip()
    if key(k) not in names: add(k,'Radio text')
    else: refs[key(k)].add('Radio text')
commands=[]
action=''
cpp=(game/'RadioMessage.cpp').read_text(encoding='utf-8-sig')
for i,line in enumerate(cpp.splitlines(),1):
    if 'RadioMessageAction::' in line:
        action=re.search(r'RadioMessageAction::(\w+)',line)[1]
    match=re.search(r'return "([^"]+)"',line)
    if not match or match[1]=='Unknown': continue
    phrase=match[1]
    effective='Bracket target' if phrase=='Bracket' else phrase
    k=key(effective)
    add(effective,'Command')
    commands.append([action,phrase,k,i,vocab.get(effective.lower(),''),','.join(str(n) for n in range(1,17) if (n,k) in index)])
sheet('RadioCommands',['Action','C++ phrase','Take','RadioMessage.cpp line','Legacy display','Indexed banks'],commands)
sheet('VoxText',['Key','Display','Recording key'],[[k,v,key(k) if not k.startswith('misc.') else k[5:]] for k,v in vocab.items()])
awards=read(data/'Awards/ceremony_voices.json')['recordings']
sheet('Ceremonies',['Faction','Type','ID','Destination','Spoken'],[[a['faction'],a['type'],a['id'],a['sound'],a['text']] for a in awards])
manifest=read(audio/'Vox/MissionBriefingReview/manifest.json')
presets={s['preset']:s['audiateVoice'] for s in manifest['speakers']}
radio_source=(game/'RadioVox.cpp').read_text(encoding='utf-8-sig')
cast=re.findall(r'TEXT\("([^"]+)"\)',next(l for l in radio_source.splitlines() if 'const Presets[]' in l))
bodies=root/'Content/OrionWardrobe/BaseBodies/Assembled'
found={p.name.removeprefix('MH_OrionPilot_').removesuffix('_BaseBody') if p.name!='MH_OrionPilot_BaseBody' else 'Pilot' for p in bodies.glob('MH_OrionPilot*BaseBody') if (p/('BP_'+p.name+'.uasset')).is_file()}
assert set(cast)==found and len(cast)==16,(found,set(cast))
# Radio casting is independent of historical briefing recordings.
radio_presets = {**presets,
    "Aera": "Alicia", "Asha": "Talia", "Jorge": "Jalen", "Pilot": "Warren",
    "Kelvin": "Caleb", "Sook-ja": "Jade", "Sunita": "Natasha",
    "Trey": "Finley", "Bruce": "Quentin", "Vivian": "Elara",
}
sheet('Casting',['Bank','MetaHuman','Audiate voice','Character','Callsign'],[
 [i,s,radio_presets[s],*next(([row['character'],row['callsign']] for row in manifest['speakers'] if row['preset']==s),['',''])]
 for i,s in enumerate(cast,1)])
narration={Path(m['fileName']).stem.lower():m['narration'] for m in manifest['missions'] if m.get('fileName')}
train={x[1].lower():x[4] for x in scripts if x[0].endswith('FlightSchool-Retakes.csv')}
current={Path(str(sound)).stem.lower():phrase for _,_,sound,phrase in review if sound and phrase and phrase.lower()!='please wait'}
audit=[]
for folder in ['Announcements','Awards','Mission','Ranks','Vox/Misc','Vox/Scenes','Vox/Train']:
    for p in sorted((root/'Content/Audio'/folder).rglob('*.uasset')):
        if p.name.startswith('DA_'):continue
        k=p.stem.lower()
        dest='/Game/'+p.relative_to(root/'Content').with_suffix('').as_posix()
        voice=presets.get(p.parent.name,'')
        text=''
        status='Listen and transcribe'
        if folder=='Awards':
            text=next((a['text'] for a in awards if a['sound'].split('.')[0]==dest),'')
            if text:status='Ceremony script'
        elif folder=='Announcements':
            text=next((a[2] for a in pa if a[-1]==dest),'')
            if text:status='PA script'
            elif k.endswith('bed'):status='Ambience only'
        elif folder=='Mission':
            text=narration.get(k,'')
            if text:status='Check against current briefing'
        elif k in train:
            text=train[k]
            status='Retake'
        elif 'misc.'+k in vocab:
            text=vocab['misc.'+k]
            status='Legacy text'
        elif k in current:
            text=current[k]
            status='Check caption'
        audit.append([folder,dest,voice,status,text])
sheet('NonRadioInventory',['Group','UE package','Briefing voice','Review','Reference only'],audit)
legacy=root/'Saved/TrafficRelease0101/legacy'
if legacy.is_dir():
    old=[]
    for p in sorted(legacy.glob('*.txt')):
        for i,s in enumerate(p.read_text(encoding='utf-8-sig').splitlines(),1):
            if s.strip():old.append([p.stem,i,s.strip()])
    sheet('ArchiveReview',['Legacy document','Line','Historic reference only'],old)
print(len(vocab),'localized phrases',len(commands),'radio actions and variations',len(audit),'other packages',len(awards),'ceremonies')

wav={}
for bank in range(1,8):
    for w in sorted((audio/f'Vox/{bank}').glob('*.wav')):
        wav[bank,key(w.stem)]=w.stem
corrections={'check_you_fire_':'Check your fire!','couragous':'Courageous','devestator':'Devastator',
             'this_is_devestator':'This is Devastator','goto_emco_3':'Go to EMCON three',
             'protsmouth':'Portsmouth','this_is_horent_4':'This is Hornet four','this_is_raptor_':'This is Raptor'}
allkeys=sorted({k for _,k in index}|set(names))
existing={k:s for (_,k),s in wav.items()}
base='/Game/Audio/Vox/Pilots'
pending=[]
allrows=[]
header=['Bank','Take','Spoken','Category','State','UE asset','Reference','MetaHuman','Audiate']
for bank in range(1,17):
    rows=[]
    for k in allkeys:
        asset=index.get((bank,k),f'{base}/{bank}/{k}.{k}')
        state='Retake' if (bank,k) in index else 'New'
        line=names.get(k, wav.get((bank,k),existing.get(k,k.replace('_',' '))))
        line=corrections.get(k,line)
        kind=' / '.join(sorted(refs[k])) or 'Existing phrase'
        if k in corrections: kind+=' / Verify legacy alias'
        reference=f'{bank}/acknowledged.wav' if bank<=7 else 'New bank'
        row=[bank,k,line,kind,state,asset,reference,cast[bank-1],radio_presets[cast[bank-1]]]
        rows.append(row)
        if state=='New': pending.append(row)
    sheet(f'Radio-{bank:02}',header,rows)
    allrows+=rows
sheet('Gaps',header,pending)
print(len(squadrons),'squadrons',len(calls),'callsigns',len(index),'indexed',len(allkeys),'per voice',len(pending),'gaps',len(scripts),'scripts',len(pa),'PA',len(review),'review')

if '--index-imports' in sys.argv:
    # Keep old paths, including the case of legacy assets. Never map a missing clip.
    extras=[]
    mask=0
    for bank in range(1,17):
        available=0
        for b,k,line,kind,state,asset,*_ in allrows:
            if b!=bank: continue
            file=root/'Content'/(asset.split('.')[0].removeprefix('/Game/')+'.uasset')
            if file.is_file() and file.stat().st_size>0:
                available+=1
                if state=='New':
                    extras.append(f'    {{ TEXT("{bank}|{k}"), TEXT("{asset}") }},')
            elif state=='Retake':
                raise ValueError(f'Missing original {asset}')
        if available==len(allkeys):
            mask|=1<<bank
        print('Voice',bank,available,'of',len(allkeys))
    # Optional names never change the numbered take sheets or block a bank.
    addon=out/'ShipNamesExtra.csv'
    if addon.exists():
        with addon.open(encoding='utf-8-sig',newline='') as source:
            for row in csv.DictReader(source):
                bank=int(row['Bank'])
                k=key(row['Say'].removesuffix('.'))
                if k in allkeys: continue
                asset=f'{base}/{bank}/{k}.{k}'
                if not 1<=bank<=16 or asset!=row['UE asset'] or not re.fullmatch(r'[a-z0-9_]+',k):
                    raise ValueError(row)
                file=root/'Content/Audio/Vox/Pilots'/str(bank)/(k+'.uasset')
                if file.is_file() and file.stat().st_size>0:
                    extras.append(f'    {{ TEXT("{bank}|{k}"), TEXT("{asset}") }},')
    (game/'RadioAdditionalAssets.inl').write_text('// Generated only for imported and verified radio clips.\n'+''.join(x+'\n' for x in extras),encoding='utf-8')
    (game/'RadioBankAvailability.inl').write_text(f'inline constexpr unsigned Imported = {mask}u;\n',encoding='utf-8')
