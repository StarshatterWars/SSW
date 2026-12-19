"""Offline coverage and rendered asset checks. No game or editor process."""
import json
from pathlib import Path
from PIL import Image

root = Path(__file__).resolve().parents[1]
ui = root/'ArtSource/UI/DeckPlans'
art = root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
index = json.loads((art/'OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
plans = json.loads((root/'Content/GameData/FlightDecks/OrionDirectory.json').read_text())
assert len(plans)==14
files=[]
def verify(path,size):
    with Image.open(path) as image:
        assert image.size==size,path
        image.verify()
    files.append(str(path.relative_to(root)).replace('\\','/'))

for deck,plan in enumerate(plans,1):
    prefix=f'D{deck:02d}'
    rooms=plan['rooms']
    assert sorted(i for s in plan['sections'] for i in s[-1])==list(range(len(rooms)))
    for room in index[str(deck)]['rooms']:
        assert len([r for r in rooms if r[0].endswith('  '+room['code']) and r[1:3]==room['door']])==1,room['code']
    for r in rooms:
        assert len(r)==3 or (len(r)==4 and r[3] is False)
        assert abs(r[1])<1000 and abs(r[2])<390
    verify(ui/f'{prefix}-Master.png',(3840,2160))
    for side in ['Port','Starboard']:
        a=ui/f'{prefix}-{side}Wall.png'
        b=art/f'Orion_{prefix}_{side}Wall.png'
        verify(a,(3840,2160))
        verify(b,(3840,2160))
        assert a.read_bytes()==b.read_bytes()
    for title,x,y,u,v,ids in plan['sections']:
        assert x<u and y<v
        for i in ids:
            assert x<=rooms[i][1]<=u and y<=rooms[i][2]<=v
        code=title if deck>=5 else 'Section-'+title
        verify(ui/f'{prefix}-{code}.png',(1920,1700))
    key=ui/f'{prefix}-RoomKey.json'
    if key.exists():
        for row in json.loads(key.read_text()):
            i=row['number']-1
            assert rooms[i][0].endswith(row['code']) and i in plan['sections'][row['frame']-1][-1]
assert any('Main Engineering' in r[0] and r[3] is False for r in plans[9]['rooms'])
print(len(files),'images;',sum(len(d['rooms']) for d in index.values()),'rooms;',
      sum(len(p['rooms']) for p in plans),'locations;',sum(len(p['sections']) for p in plans),'sections')
if __name__=='__main__':
    import sys
    if '--paths' in sys.argv:print(*files,sep='\n')
