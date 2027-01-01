from pathlib import Path
import csv, re, io

root = Path(__file__).resolve().parents[1]/'ArtSource/Audio/Vox'
sheets = root/'RecordingBatch'
out = root/'Audiate'
lines = """joker|Joker fuel.|Early fuel threshold, plan separation
bingo|Bingo fuel.|Recovery fuel reached, return now
bingo_rtb|Bingo fuel, returning to base.|Leaving station at recovery threshold
minimum|Minimum fuel.|Cannot accept further delay
emergency|Mayday, emergency fuel!|Fuel emergency, priority landing
empty|Mayday, out of fuel!|Fuel exhausted
vampire_missile_warning|Vampire! Vampire! Vampire!|Hostile anti-ship missile, one urgent take per raid
multiple_vampires|Multiple vampires inbound!|Confirmed anti-ship salvo
missile_defensive|Missile inbound, defending!|Pilot evading a missile
spike|Spiked!|Hostile radar tracking pilot
mud|Mud spike!|Ground radar tracking pilot
defeat|Missile defeated.|Confirmed evasion
bogey|Bogey, unknown contact.|Unidentified aircraft
bandit|Bandit, radar contact.|Identified adversary, no automatic fire clearance
no_joy|No joy.|Cannot see target
visual|Visual, friendly.|Friendly in sight
blind|Blind, lost visual.|Lost sight of friendly
merged|Merged!|Close pass with opposing fighter
pitbull|Pitbull!|Active radar missile autonomous
guns|Guns, guns, guns!|Cannon burst
rifle|Rifle!|Air to surface missile launch
pickle|Pickle!|Bomb release
winchester|Winchester.|No usable ordnance remaining
dry_guns|Guns dry.|Cannon ammunition depleted
inbound|Marshal, inbound for recovery.|Entering carrier recovery
holding|Established in marshal.|Holding at assigned station
ball|I have the ball.|Glideslope indicator in sight
clara|Clara.|Cannot see glideslope indicator
waveoff|Waving off!|Pilot aborts approach
bolter|Bolter, going around!|Missed arrestment on equipped decks only
foul|Foul deck, going around!|Landing area obstructed
clear|Clear of the landing area.|Aircraft off active deck"""
def read(path):
    with path.open(encoding='utf-8-sig',newline='') as f:
        return list(csv.DictReader(f))
def key(s):
    return re.sub('[^a-z0-9]','',s.lower())
def emit(path,data):
    if path.exists():
        assert path.read_text(encoding='utf-8-sig') == data, path
    else:
        path.write_text(data,encoding='utf-8')
items = [s.split('|') for s in lines.splitlines()]
cast = read(sheets/'Casting.csv')
assert len(set(key(x[1]) for x in items)) == len(items) == 32
assert [int(x['Bank']) for x in cast] == list(range(1,17))
rows = []
for c in cast:
    bank = c['Bank']
    old = read(out/bank/'Session/Takes.csv')
    for i,(take,say,cue) in enumerate(items,1):
        wav = 'nav_'+take
        assert not any(key(r['Say'])==key(say) or r['WAV'].lower()==wav+'.wav' for r in old),say
        rows.append([bank,c['MetaHuman'],c['Audiate voice'],i,say,cue,wav+'.wav',f'/Game/Audio/Vox/Pilots/{bank}/{wav}.{wav}'])
assert len(set(r[-1] for r in rows))==512
buf = io.StringIO()
writer = csv.writer(buf,lineterminator='\n')
writer.writerow(['Bank','MetaHuman','Audiate','Line','Say','Cue','WAV','UE asset'])
writer.writerows(rows)
emit(sheets/'NavalAviation.csv',buf.getvalue())
script = '\n\n'.join(x[1] for x in items)+'\n'
emit(out/'RecordingRuns/NavalAviation.txt',script)
for c in cast:
    emit(out/c['Bank']/'Session/NavalAviation.txt',script)
print(len(read(sheets/'NavalAviation.csv')), 'supplemental takes')

# Pilot acknowledgement on initial ground or approach contact, not the broadcast.
alphabet = read(sheets/'ATIS.csv')[:26]
assert ''.join(x['Clip'][0] for x in alphabet)=='abcdefghijklmnopqrstuvwxyz'
replies = []
for c in cast:
    bank = c['Bank']
    old = read(out/bank/'Session/Takes.csv')
    phrases = []
    for i,code in enumerate(alphabet,1):
        phrase = "With information "+code['Audiate text']+"."
        take = 'atis_with_information_'+code['Clip']
        assert not any(key(r['Say'])==key(phrase) or r['WAV'].lower()==take+'.wav' for r in old)
        phrases.append(phrase)
        replies.append([bank,c['MetaHuman'],c['Audiate voice'],i,code['Clip'],phrase,take+'.wav',f'/Game/Audio/Vox/Pilots/{bank}/{take}.{take}'])
    text = '\n\n'.join(phrases)+'\n'
    emit(out/c['Bank']/'Session/PilotATIS.txt',text)
assert len(set(r[-1] for r in replies))==416
buf = io.StringIO()
writer = csv.writer(buf,lineterminator='\n')
writer.writerow(['Bank','MetaHuman','Audiate','Line','ATIS code','Say','WAV','UE asset'])
writer.writerows(replies)
emit(sheets/'PilotATIS.csv',buf.getvalue())
emit(out/'RecordingRuns/PilotATIS.txt',text)
print(len(read(sheets/'PilotATIS.csv')), 'pilot replies')


# Traffic Stop pilot lines. Do not announce the suspect until the cargo scan succeeds.
customs = [
    ('on_station','Dispatch, on station for customs patrol.'),
    ('scan','Customs inspection. Hold course for cargo scan.'),
    ('clear','Cargo checks out. Cleared to proceed.'),
    ('pursue','Contraband confirmed. In pursuit.'),
    ('stop','Police! Cut your engines and stand by for boarding.'),
    ('detained','Dispatch, transport detained. Returning to base.'),
    ('harm','Cease fire! Civilian transport damaged!'),
    ('escape','Dispatch, we lost the runner.'),
]
buf = io.StringIO()
writer = csv.writer(buf,lineterminator='\n')
writer.writerow(['Bank','MetaHuman','Audiate','Line','Say','WAV','UE asset'])
text = '\n\n'.join(say for _,say in customs)+'\n'
for c in cast:
    bank = c['Bank']
    for i,(suffix,say) in enumerate(customs,1):
        take = 'customs_'+suffix
        writer.writerow([bank,c['MetaHuman'],c['Audiate voice'],i,say,take+'.wav',f'/Game/Audio/Vox/Pilots/{bank}/{take}.{take}'])
    emit(out/bank/'Session/PoliceCustoms.txt',text)
emit(out/'RecordingRuns/PoliceCustoms.txt',text)
emit(sheets/'PoliceCustoms.csv',buf.getvalue())
print(len(read(sheets/'PoliceCustoms.csv')), 'police calls')
