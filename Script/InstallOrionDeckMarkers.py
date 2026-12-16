"""Install the Deck 11 two-line identifier by room doors and stair/lift approaches.
Run via UnrealEditor-Cmd PythonScript. Use -VerifyDeckMarkers for read-only checks.
"""
import unreal as u
import math, json
from pathlib import Path

plans = Path(u.Paths.project_dir())/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
access = json.loads((plans/'OrionDeckPlanAccess.json').read_text(encoding='utf8'))
decks = json.loads((plans/'OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
editor = u.get_editor_subsystem(u.EditorAssetSubsystem)
layout = editor.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
groups = list(layout.get_editor_property('mesh_groups'))
signs = list(layout.get_editor_property('interior_signs'))
cube = editor.load_asset('/Engine/BasicShapes/Cube')
verify = '-VerifyDeckMarkers' in u.SystemLibrary.get_command_line()
def prop(o,key):
    return o.get_editor_property(key)

def coords(t):
    return [round(n,1) for n in t.translation.to_tuple()]
def text(s):
    return str(prop(s,'text'))
def xy(t):
    return t.translation.x,t.translation.y

reference = next(prop(s,'transform') for s in signs if text(s)=='DECK\n11')
material = None
walls = []
for group in groups:
    if prop(group,'mesh')!=cube or prop(group,'hidden'):
        continue
    for t in prop(group,'transforms'):
        a,b,c = [round(abs(n)*100,2) for n in t.scale3d.to_tuple()]
        if abs(a-68)<1 and abs(c-62)<1 and (reference.translation-t.translation).length()<10:
            material = list(prop(group,'materials'))
        if c<160 or min(a,b)>85 or max(a,b)<135:
            continue
        angle=t.rotation.rotator().yaw
        if abs(angle-round(angle/90)*90)>.1:
            continue
        if round(angle/90)%2:
            a,b=b,a
        x,y,z=coords(t)
        walls.append((x,y,z,a,b,c))
assert material
labels = [(text(s),prop(s,'transform')) for s in signs]
existing = {tuple(coords(t)):label for label,t in labels if label.startswith('DECK\n')}
used = [(x,y,z) for label,t in labels if not label.startswith('DECK\n') for x,y,z in [coords(t)]]
new = {}
report = {}
def mount(deck,wallx,wally,nx,ny):
    z = decks[deck]['floor_z_cm'] + 225
    # Back face flush with the bulkhead. Text sits 7 mm proud of the front.
    x,y = wallx+nx*9.7,wally+ny*9.7
    if any(abs(z-Z)<60 and (x-X)**2+(y-Y)**2<165**2 for X,Y,Z in used):
        return False
    if any(abs(z-Z)<80 and (x-X)**2+(y-Y)**2<990**2 for X,Y,Z in new):
        return False
    key=tuple(round(n,1) for n in (x,y,z))
    if any(abs(z-Z)<80 and (x-X)**2+(y-Y)**2<990**2 and key!=(X,Y,Z) for X,Y,Z in existing):
        return False
    yaw=math.degrees(math.atan2(ny,nx))
    value=f'DECK\n{int(deck):02d}'
    new[key]=value
    report.setdefault(deck,[]).append(dict(center_cm=list(key),yaw=yaw))
    if key in existing:
        assert existing[key]==value
        return True
    assert not verify,(deck,key)
    sign=u.OrionInteriorSign()
    sign.set_editor_properties(dict(text=value,size=18,transform=u.Transform(location=u.Vector(x,y,z),rotation=u.Rotator(yaw=yaw))))
    signs.append(sign)
    backing=u.Transform(location=u.Vector(wallx+nx*4.5,wally+ny*4.5,z),scale=u.Vector(.09,.68,.62),rotation=u.Rotator(yaw=yaw))
    batches.setdefault((deck,int(x//10000)),[]).append(backing)
    return True

batches={}
for deck,info in decks.items():
    if deck=='11':
        continue
    z=info['floor_z_cm']+225
    for kind,ax,ay,title in access[deck]:
        candidates=[]
        for x,y,h,a,b,c in walls:
            if abs(z-h)+33>c/2:
                continue
            if a>b:
                nx,ny=0,1 if ay*100>=y else -1
                px,py=x+max(52-a/2,min(a/2-52,ax*100-x)),y+ny*b/2
            else:
                nx,ny=1 if ax*100>=x else -1,0
                px,py=x+nx*a/2,y+max(52-b/2,min(b/2-52,ay*100-y))
            distance=math.hypot(px-ax*100,py-ay*100)
            if distance<2200:
                candidates.append((distance,px,py,nx,ny))
        for _,px,py,nx,ny in sorted(candidates):
            if mount(deck,px,py,nx,ny):
                break
    for name,t in labels:
        if not name.startswith(f'D{int(deck):02d}-') or '\n' not in name:
            continue
        x,y=xy(t)
        ny=1 if t.rotation.rotator().yaw>0 else -1
        for offset in (235,-235):
            if mount(deck,x+offset,y-5*ny,0,ny):
                break
for batch in batches.values():
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=cube,materials=material,transforms=batch,chase_row=-1,walk_collision=False))
    groups.append(g)
u.log('MARKERS '+str({k:len(report.get(k,[])) for k in decks}))
path=plans/'OrionDeckMarkers.json'
if verify:
    assert json.loads(path.read_text(encoding='utf-8'))==report
elif batches:
    layout.set_editor_property('interior_signs',signs)
    layout.set_editor_property('mesh_groups',groups)
    assert editor.save_loaded_asset(layout,False)
    path.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
