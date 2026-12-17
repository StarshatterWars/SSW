"""Deck 13 shop fit. Pass -ApplyShops once or -VerifyShops to verify a saved fit."""
from collections import Counter
from pathlib import Path
import unreal as u, json
root=Path(u.Paths.project_dir())
plans=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
data=json.loads((plans/'OrionDeckPackPlacement.json').read_text())
source=plans/'OrionRoomIndex.json'
document=json.loads(source.read_text(encoding='utf-8'))
index=document['decks']
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
sections=[]
for ref in layout.get_editor_property('interior_sections'):
    obj=ref.get_editor_property('asset')
    assert obj
    sections.append((obj,'rooms',list(obj.get_editor_property('rooms'))))
sections.append((layout,'officer_quarters',list(layout.get_editor_property('officer_quarters'))))
def bounds(f):
    b=f.get_editor_property('mesh').get_bounding_box()
    t=f.get_editor_property('transform')
    pts=[t.transform_location(u.Vector(x,y,z)) for x in (b.min.x,b.max.x) for y in (b.min.y,b.max.y) for z in (b.min.z,b.max.z)]
    return [round(op(getattr(pt,k) for pt in pts),2) for op in (min,max) for k in 'xyz']
def room_at(deck,r):
    x,y=r['door']
    if deck in ('6','7'):
        y+=r['side']  # Store templates are inset one metre from the doorway.
    anchor=u.Vector(100*x,100*y,index[deck]['floor_z_cm'])
    matches=[(obj,key,group,p) for obj,key,group in sections for p in group if (p.get_editor_property('transform').translation-anchor).length()<2]
    assert len(matches)==1,(r['code'],len(matches))
    return matches[0]
args=u.SystemLibrary.get_command_line().split()
write='-ApplyShops' in args
verify='-VerifyShops' in args
assert not (write and verify)
roles={'D13-S-01':'Fighter launch prep','D13-P-04':'Fighter launch prep',
       'D13-S-02':'Fighter equipment store','D13-P-05':'Lower deck crew mess',
       'D13-S-03':'Fighter workshop','D13-P-06':'Fighter workshop'}
get=lambda o,k:o.get_editor_property(k)
V=u.Vector
def asset(f):return get(f,'mesh').get_path_name()
def model(f):return get(f,'mesh').get_name()
def prop(m,t,materials=None):
    f=u.OrionQuarterProp()
    f.set_editor_properties(dict(mesh=m,transform=t,materials=materials or [],collision=True))
    return f
def center(f):
    b=bounds(f)
    return [(b[i]+b[i+3])/2 for i in range(3)]
def move(f,x,y):
    t=get(f,'transform')
    a,b,c=center(f)
    tr=u.Transform(location=t.translation+V(x-a,y-b,0),rotation=t.rotation.rotator(),scale=t.scale3d)
    return prop(get(f,'mesh'),tr,get(f,'materials'))
def machine(n,x,y,side):
    mesh=assets.load_asset('/Game/Models/Orion/Equipment/MachineShop/SM_Orion'+n)
    assert mesh
    b=mesh.get_bounds()
    # Face +Y towards the through aisle. Retain the original proportions.
    k=min(1.,174/(2*b.box_extent.x),116/(2*b.box_extent.y),196/(2*b.box_extent.z))
    t=u.Transform(rotation=u.Rotator(yaw=90*side),scale=V(k,k,k))
    t.translation=V(x,y,k*b.box_extent.z)-t.transform_location(b.origin)
    return prop(mesh,t)
def separate(a,b,gap):
    return any(a[j+3]+gap<=b[j] or b[j+3]+gap<=a[j] for j in range(3))
targets={r['code']:room_at('13',r) for r in data['13']['rooms']}
rooms=index['13']['rooms']
changed=set()
def update(path,doc,compact=False):
    old=path.read_text(encoding='utf8')
    if json.loads(old)==doc:return
    assert not verify,path
    if write:path.write_text(json.dumps(doc,indent=None if compact else 2,separators=(',',':') if compact else None,ensure_ascii=False)+'\n',encoding='utf8')
def items(p):
    return list(get(p,'furnishings') or get(u.get_default_object(get(p,'room_class')),'furnishings'))
donor=items(targets['D13-S-01'][3])
table=[f for f in donor if model(f) in ('SM_OrionMessTable','SM_Chair_Dinning') and center(f)[0]>400]
bench=next((f for f in donor if model(f)=='SM_OrionTransitBench'),None)
newfit=bool(table)
if newfit:assert len(table)==5 and bench and not verify
for code,(obj,key,group,p) in targets.items():
    base=items(p)
    added=[]
    if newfit:
        if code=='D13-P-05':
            # Retain the rear stores, clear the central lane, seat the crew in the side bays.
            base=[f for f in base if center(f)[1]>710]
            for side in (-1,1):
                for y in (208,539):
                    for f in table:
                        a,b,c=center(f)
                        added.append(move(f,side*782+a-555,y+b-190))
                added.append(move(bench,side*311,491))
        elif code!='D13-S-02':
            base=[f for f in base if model(f) not in ('SM_OfficeDesk_V2','SM_Chair_Dinning','SM_OrionMessTable','SM_OrionTransitBench','SM_BedroomCloset','SM_Crate_B')]
            if code in ('D13-S-01','D13-P-04'):
                for side,n in ((-1,'FittingBench'),(1,'CableStation')):
                    added.append(machine(n,side*295,218,side))
                added.append(machine('PowerRegulator',-300,503,-1))
            else:
                for side,n in ((-1,'RotorStand'),(1,'DriveServiceUnit')):
                    added.append(machine(n,side*295,222,side))
                added.append(machine('FabricationCabinet',-300,507,-1))
    # Rolling cages belong in the equipment store, away from work and dining areas.
    removed=[f for f in base if model(f) in ('SM_OrionServiceRack','SM_CargoRack') and code!='D13-S-02']
    if verify:assert not removed,code
    fs=[f for f in base if f not in removed]
    for f in added:
        b=bounds(f)
        for other in fs:
            assert separate(b,bounds(other),6),(code,model(f),b,model(other),bounds(other))
        fs.append(f)
    for f in fs:
        a,b,c,d,e,h=bounds(f)
        assert d<=-160 or a>=160,(code,model(f),bounds(f))
        for x in (-430,430):
            assert separate(bounds(f),[x-10,320,0,x+10,680,248],0),(code,model(f))
    if code=='D13-P-05':
        assert sum(model(f)=='SM_Chair_Dinning' for f in fs)==16
    elif code!='D13-S-02':
        assert sum('/MachineShop/' in asset(f) for f in fs)==3
    u.log(f'SHOP_CHECK {code} {roles[code]} props={len(fs)} aisle_cm=320')
    row=next(r for r in rooms if r['code']==code)
    record=next(a for a in index['13']['authored_room_actors'] if a['actor']==row['authored_room_actors'][0])
    if added or removed:
        record['contents']=[dict(asset=a,count=n) for a,n in sorted(Counter(map(asset,fs)).items())]
        row['wall_stations']=[w for w in row.get('wall_stations',[]) if any(model(f).endswith(w['model']) for f in fs)]
        p.set_editor_property('furnishings',fs)
        changed.add(obj.get_path_name())
    if verify:assert Counter(map(asset,fs))=={v['asset']:v['count'] for v in record['contents']},code
    row['name']=roles[code]
for r in data['13']['rooms']:r['name']=roles[r['code']]
signs=list(get(layout,'interior_signs'))
seen=set()
for s in signs:
    text=str(get(s,'text'))
    for code,name in roles.items():
        if text.startswith(code):
            caption=code+'\n'+name.upper()
            assert not verify or text==caption
            s.set_editor_property('text',u.Text(caption))
            seen.add(code)
assert seen==set(roles),seen
if write:
    for obj,key,group in sections:
        if obj.get_path_name() in changed:
            obj.set_editor_property(key,group)
            assert assets.save_loaded_asset(obj,False)
    layout.set_editor_property('interior_signs',signs)
    assert assets.save_loaded_asset(layout,False)
update(source,document)
update(plans/'OrionDeckPackPlacement.json',data,True)
for filename,field in [('OrionRoomLights.json','name'),('OrionLogistics.json','room')]:
    path=plans/filename
    doc=json.loads(path.read_text(encoding='utf8'))
    for code,name in roles.items():
        if code in doc:doc[code][field]=name
    update(path,doc)
