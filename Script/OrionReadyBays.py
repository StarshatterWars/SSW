"""Move four existing Stallions slots to the Deck 13 ready bays without duplicating the inventory."""
from pathlib import Path
import unreal as u,json
root=Path(u.Paths.project_dir())
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
get=lambda obj,k:obj.get_editor_property(k)
apply='-FitReadyBays' in u.SystemLibrary.get_command_line().split()
rows=list(get(layout,'aircraft_berths'))
lights=list(get(layout,'lights'))
V=u.Vector
count=0
positions=[]
for row in rows:
    mesh=get(row,'mesh')
    b=mesh.get_bounding_box()
    t=get(row,'transform')
    slot=get(row,'slot')+1
    if str(get(row,'squadron'))!='Stallions' or not 9<=slot<=12:continue
    assert str(get(row,'berth_id'))==f'D14-P-F1-{slot:02}' and mesh.get_name()=='Falcon'
    side=-1 if slot<11 else 1
    x=57000 if slot%2 else 62500
    y=side*9800
    z=-2034.1747139
    tr=u.Transform(rotation=u.Rotator(yaw=180 if side>0 else 0),scale=t.scale3d)
    tr.translation=V(x,y,z+.45)-tr.transform_location(V((b.min.x+b.max.x)/2,(b.min.y+b.max.y)/2,b.min.z))
    ext=tr.transform_location(b.max)-V(x,y,z)
    u.log('HEAD_CHECK ready '+str((slot,x,y,ext.to_tuple())))
    assert abs(ext.x)<2450 and abs(ext.y)<1420 and ext.z<900
    if apply:row.set_editor_property('transform',tr)
    else:assert (t.translation-tr.translation).length()<.1
    for dx in (-1100,0,1100):
        positions.append(V(x+dx,y,z+ext.z+150))
    count+=1
assert count==4 and len(rows)==80
assert len({(str(get(r,'squadron')),get(r,'slot')) for r in rows})==80
for at in positions:
    lamps=[f for f in lights if (get(f,'position')-at).length()<.1]
    if apply and not lamps:
        lamp=u.OrionLaunchLight()
        lamp.set_editor_properties(dict(position=at,intensity=32000,radius=1780))
        lights.append(lamp)
    else:assert len(lamps)==1
# Permanent flush apron plates remain clear of wing and tow height.
groups=list(get(layout,'mesh_groups'))
signs=list(get(layout,'interior_signs'))
cube=u.load_asset('/Engine/BasicShapes/Cube')
navy=u.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandBlue')
plates=[]
directory={}
for r in rows:
    t=get(r,'transform')
    box=get(r,'mesh').get_bounding_box()
    c=t.transform_location((box.min+box.max)*.5)
    floor=t.transform_location(box.min).z-.45
    half=abs(t.transform_location(box.max).y-c.y)
    key=str(get(r,'berth_id'))
    side=1 if c.y>0 else -1
    deck=13 if floor>-3000 else 14
    code=key if deck==14 else 'D13-'+('S' if side>0 else 'P')+'-F1-'+('01' if c.x<60000 else '02')
    at=V(c.x,c.y-side*(half+235),floor+1)
    plates.append(u.Transform(location=at,scale=V(8,1.85,.012)))
    caption=code+'   /   '+str(get(r,'squadron')).upper()+'\n'+str(get(r,'design')).upper()
    tr=u.Transform(location=at+V(0,0,1),rotation=u.Rotator(pitch=90,yaw=-side*90))
    matches=[sig for sig in signs if str(get(sig,'text')).startswith(code+'   /   ')]
    if apply:
        for sig in matches:signs.remove(sig)
        sig=u.OrionInteriorSign()
        sig.set_editor_properties(dict(text=u.Text(caption),size=42.,transform=tr))
        signs.append(sig)
    else:
        assert len(matches)==1 and str(get(matches[0],'text'))==caption
        assert (get(matches[0],'transform').translation-tr.translation).length()<1
    directory[code]=dict(inventory=key,squadron=str(get(r,'squadron')),slot=get(r,'slot')+1,aircraft=str(get(r,'design')),center_cm=[round(v,1) for v in c.to_tuple()])
assert len(directory)==80
matching=[g for g in groups if get(g,'mesh')==cube and len(get(g,'transforms'))==80 and (get(g,'transforms')[0].translation-plates[0].translation).length()<1]
path=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionBayDirectory.json'
# Bridge the gap between the inboard apron and the two existing shop slabs.
steel=u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
assert steel
apron=[]
def block(x,y,h,l,w,d):
    apron.append(u.Transform(location=V(x,y,z+h),scale=V(l/100,w/100,d/100)))
def wash(at):
    existing=[a for a in lights if (get(a,'position')-at).length()<.1]
    if apply and not existing:
        a=u.OrionLaunchLight()
        a.set_editor_properties(dict(position=at,intensity=18000,radius=1650))
        lights.append(a)
    else:assert len(existing)==1
for side in (-1,1):
    block(60600,8850*side,-16.5,11800,3700,33)
    for h in (50,105):
        block(60600,7010*side,h,11800,8,8)
        for x in (54710,66490):block(x,8850*side,h,8,3700,8)
    for x in range(54710,66491,190):block(x,7010*side,54,8,8,108)
    for x in (54710,66490):
        for y in range(7200,10701,190):block(x,y*side,54,8,8,108)
    for x in range(55000,66500,1050):
        for y in (7970,10950):wash(V(x,y*side,z+480))
old=[g for g in groups if get(g,'mesh')==cube and len(get(g,'transforms')) and (get(g,'transforms')[0].translation-apron[0].translation).length()<1]
if apply:
    for g in old:groups.remove(g)
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=cube,materials=[steel],transforms=apron,walk_collision=True,chase_row=-1))
    groups.append(g)
else:assert len(old)==1 and get(old[0],'walk_collision') and len(get(old[0],'transforms'))==len(apron)
for plate in plates:
    at=plate.translation
    if at.z<-3000:
        sign=1 if at.y>0 else -1
        for dy in (-850,1150):wash(at+V(0,sign*dy,580))
# Amber taxi edge dashes flank each bay entrance. Leave the plate and tow line clear.
guide=u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideYellow')
assert guide
marks=[]
for plate in plates:
    at=plate.translation
    sign=1 if at.y>0 else -1
    for dx in (-1080,-630,630,1080):
        marks.append(u.Transform(location=at+V(dx,-sign*160,-.55),scale=V(2.4,.15,.006)))
    for dx in (-1400,1400):
        for dy in (100,550,1000):
            marks.append(u.Transform(location=at+V(dx,sign*dy,-.55),scale=V(.15,2.4,.006)))
prior=[g for g in groups if get(g,'mesh')==cube and guide in get(g,'materials') and len(get(g,'transforms'))==len(marks)]
if apply:
    for g in prior:groups.remove(g)
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=cube,materials=[guide],transforms=marks,walk_collision=False,chase_row=-1))
    groups.append(g)
else:assert len(prior)==1 and not get(prior[0],'walk_collision')
gear=[u.load_asset('/Game/Models/LandingGear/'+n) for n in ('NoseGear','RightGear','LeftGear')]
assert all(gear)
if apply:layout.set_editor_property('falcon_parking_gear',gear)
else:assert list(get(layout,'falcon_parking_gear'))==gear
# Keep all suspended services above the deployed airframe and the clear taxi lane.
pipe=u.load_asset('/Game/Models/Orion/Corridors/SM_OrionCeilingPipe_6m')
vent=u.load_asset('/Game/Models/Orion/LaunchBay/Briefing/M_BriefingWallVent')
lens=u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideNormal')
trim=u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
metal=u.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')
kit='/Game/Models/Orion/Equipment/LowerDeckIndustrial/SM_Orion'
pump=u.load_asset(kit+'ServicePump')
case=u.load_asset(kit+'PartsCase')
def fit(mesh,mats,items,solid=False):
    ts=[]
    b=mesh.get_bounds()
    for x,y,h,w,d,depth in items:
        scale=V(w,d,depth)/(b.box_extent*2)
        ts.append(u.Transform(location=V(x,y,z+h)-b.origin*scale,scale=scale))
    prior=[g for g in groups if get(g,'mesh')==mesh and len(get(g,'transforms')) and (get(g,'transforms')[0].translation-ts[0].translation).length()<.1]
    if apply:
        for g in prior:groups.remove(g)
        g=u.OrionLaunchMeshGroup()
        g.set_editor_properties(dict(mesh=mesh,materials=mats,transforms=ts,walk_collision=solid,chase_row=-1))
        groups.append(g)
    else:assert len(prior)==1 and len(get(prior[0],'transforms'))==len(ts)
sides=(-1,1)
fit(cube,[steel],[(60600,i*8850,980,11800,3700,22) for i in sides])
fit(cube,[metal],[(x,i*8850,946,25,3690,46) for i in sides for x in range(54800,66500,580)])
fit(pipe,[trim,steel,metal,trim],[(x,i*y,911,589,165,24) for i in sides for x in range(54995,66500,590) for y in (7400,10300)])
fit(cube,[vent],[(x,i*8920,952,390,320,12) for i in sides for x in range(55090,66400,580)])
fit(cube,[lens],[(x,i*y,919,370,44,9) for i in sides for x in range(55090,66400,580) for y in (8030,9770)])
fit(pump,[],[(x,i*9510,85,115,100,170) for x in (55350,60850) for i in sides],True)
fit(case,[],[(x,i*y,32,110,80,64) for x in (55350,60850) for i in sides for y in (9320,9690)],True)
for i in sides:
    for x in (57000,62500):
        for dx in (-900,900):wash(V(x+dx,i*9510,z+815))
# D14's inboard edge faces vacuum across the gap to the main hull.
# Keep the recovery transfer and the lift clear. Height is relative to D13.
low=-5500.-z
banks=[(-60100,-42800),(-37800,-34300)]
fit(cube,[steel],[((a+b)/2,i*14620,low+59,b-a,18,118) for i in sides for a,b in banks],True)
fit(cube,[guide],[((a+b)/2,i*14620,low+120,b-a,19,3) for i in sides for a,b in banks])
fit(cube,[lens],[(x,i*15400,low+1180,470,46,9) for i in sides for x in range(-59100,-43000,860)])
# Light the D12 equipment passage on both sides of the original floor joint.
high=-654.1747139-z
columns=list(range(48200,63400,820))
fit(cube,[steel],[(55675,i*8520,high+190,15500,18,380) for i in sides],True)
fit(cube,[metal],[(x,i*8500,high+189,30,22,378) for i in sides for x in columns])
fit(cube,[navy],[(55675,i*8508,high+120,15500,10,20) for i in sides])
fit(cube,[lens],[(x,i*y,high+337,410,36,9) for i in sides for x in columns for y in (6370,7910)])
fit(cube,[vent],[(x,i*8508,high+235,340,10,86) for i in sides for x in columns[1::2]])
fit(pipe,[trim,steel,metal,trim],[(x,i*8230,high+321,818,140,24) for i in sides for x in columns])
for i in sides:
    for x in columns:
        for y in (6370,7910):
            at=V(x,i*y,z+high+302)
            current=[a for a in lights if (get(a,'position')-at).length()<.1]
            if apply and not current:
                a=u.OrionLaunchLight()
                a.set_editor_properties(dict(position=at,intensity=5700,radius=1060))
                lights.append(a)
            else:assert len(current)==1
# Equipment alcoves have an 18 cm backing wall and open cross passages at each end.
alcoves=(55900,57000,58100,59200)
fit(cube,[steel],[(x,i*5890,high+190,850,18,380) for i in sides for x in alcoves],True)
fit(cube,[trim],[(x+dx,i*5930,high+102,116,62,204) for i in sides for x in alcoves for dx in (-280,280)],True)
fit(cube,[vent],[(x,i*5901,high+128,305,6,128) for i in sides for x in alcoves])
fit(cube,[lens],[(x,i*5910,high+265,400,12,6) for i in sides for x in alcoves])
rack=u.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Engineering/Fenris_Engineering_Prop_ServerRack11_001')
b=rack.get_bounds()
modules=[]
for i in sides:
    for x in alcoves:
        for dx in (-280,280):
            for tier in range(6):
                t=u.Transform(rotation=u.Rotator(yaw=i*90),scale=V(12,104,28)/(b.box_extent*2))
                t.translation=V(x+dx,i*5966,z+high+26+tier*30)-t.transform_location(b.origin)
                modules.append(t)
old=[g for g in groups if get(g,'mesh')==rack and len(get(g,'transforms'))==len(modules) and (get(g,'transforms')[0].translation-modules[0].translation).length()<1]
if apply:
    for g in old:groups.remove(g)
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=rack,transforms=modules,walk_collision=False,chase_row=-1))
    groups.append(g)
else:assert len(old)==1
# Cross-light the landing gear and rear fuselage from outside the wing shadow.
for i in sides:
    for x in (-58200,-53800,-49400,-45000,-36200):
        for dx in (-900,900):
            wash(V(x+dx,i*15250,-5120))
            wash(V(x+dx,i*17000,-4600))
    for x in (57000,62500):
        for dx in (-850,850):wash(V(x+dx,i*8350,z+330))
if apply:
    for g in matching:groups.remove(g)
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=cube,materials=[navy],transforms=plates,walk_collision=False,chase_row=-1))
    groups.append(g)
    layout.set_editor_properties(dict(aircraft_berths=rows,lights=lights,mesh_groups=groups,interior_signs=signs))
    assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
    path.write_text(json.dumps(directory,indent=2)+'\n')
else:assert len(matching)==1 and json.loads(path.read_text())==directory
u.log('HEAD_CHECK nameplates='+str(len(directory)))
