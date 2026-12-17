"""Fit or verify the overhead service runs in aft watch and the six D13 shops."""
from pathlib import Path
import unreal as u
import json

root=Path(u.Paths.project_dir())
plans=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
shops=json.loads((plans/'OrionDeckPackPlacement.json').read_text())['13']
args=u.SystemLibrary.get_command_line().split()
write='-FitOverheads' in args
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
get=lambda obj,key:obj.get_editor_property(key)
groups=list(get(layout,'mesh_groups'))
V=u.Vector
cube=u.load_asset('/Engine/BasicShapes/Cube')
pipe=u.load_asset('/Game/Models/Orion/Corridors/SM_OrionCeilingPipe_6m')
trim=u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
steel=u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
metal=u.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')
vent=u.load_asset('/Game/Models/Orion/LaunchBay/Briefing/M_BriefingWallVent')
assert all((cube,pipe,trim,steel,metal,vent))
specs={'panels':(cube,[trim]),'ribs':(cube,[steel]),'clamps':(cube,[metal]),
       'grilles':(cube,[vent]),'pipes':(pipe,[trim,steel,metal,trim])}
pieces={k:[] for k in specs}
report=[]
def fit(name,x,y,drop,w,d,h):
    assert drop>=h/2 and drop+h/2<=height-280
    mesh=specs[name][0]
    b=mesh.get_bounds()
    center=V(cx+x,side*(cy+y),floor+height-drop)
    scale=V(w,d,h)/(b.box_extent*2)
    tr=u.Transform(location=center-b.origin*scale,scale=scale)
    assert (tr.transform_location(b.origin)-center).length()<.1
    pieces[name].append(tr)
    if name=='pipes':
        report.append(dict(room=room,center_cm=list(center.to_tuple()),size_cm=[w,d,h]))
def run(y,width,count,depth,diameter):
    span=width/count
    for j in range(count):
        fit('pipes',(j+.5)*span-width/2,y,depth,span-.4,diameter,diameter*.14)
    for j in range(count+1):
        fit('clamps',j*span-width/2,y,depth+diameter*.07+1,8,diameter+14,3)
        for s in (-1,1):
            fit('clamps',j*span-width/2,y+s*(diameter/2+5),depth/2,6,4,depth)
for side in (-1,1):
    room='D02 aft watch '+('S' if side==1 else 'P')
    cx,cy,floor,height=-70100,1850,19700,728
    # Inner and outer cable trays flank the suspended work lights.
    for y in (-805,808):run(y,2950,5,38,170)
    for x in range(-1500,1501,500):
        fit('ribs',x,0,12,18,2060,24)
        fit('clamps',x,0,25,24,2060,3)
    for x in range(-1250,1251,500):
        for y in (-435,435):
            fit('panels',x,y,3,487,835,6)
        fit('ribs',x,0,10,490,110,10)
        fit('grilles',x,0,16,322,80,4)
    for y in (-650,350,530):
        fit('ribs',0,y,9,3650,18,10)
    # Suspended steel bulkheads catch the corridor light above the open aisles.
    # Keep 2.84 m headroom and leave the central lift shaft clear.
    def screen(x,y,w,d):
        fit('ribs',x,y-cy,222,w,d,444)
        fit('panels',x,y-cy,432,w+2,d+2,22)
        fit('panels',x,y-cy,73,w+2,d+2,10)
    for x in range(-1600,1601,400):
        for y in (600,3120):
            screen(x,y,395,18)
    for x in (-1800,1800):
        for y in (920,1540,2160,2780):
            screen(x,y,18,615)
for r in shops['rooms']:
    room=r['code']
    side=r['side']
    cx,cy,floor,height=100*r['door'][0],12700,shops['floor'],shops['height']
    for y in (-307,307):run(y,2140,4,30,208)
    for x in (-935,-430,430,935):
        fit('ribs',x,0,10,20,958,20)
        fit('clamps',x,0,21,25,958,3)
    for x in (-704,0,704):
        for y in (-122,122):
            fit('panels',x,y,4,322,148,8)
            fit('grilles',x,y,9,260,84,4)
        for dx in (-176,176):
            fit('ribs',x+dx,0,9,12,390,18)
            fit('clamps',x+dx,0,19,14,390,3)
    for s in (-1,1):
        fit('panels',s*365,0,3,334,375,6)

def signature(t):
    return tuple(round(v,3) for v in (*t.translation.to_tuple(),*t.scale3d.to_tuple()))
for key,(mesh,mats) in specs.items():
    ts=pieces[key]
    matches=[]
    for g in groups:
        if get(g,'mesh')!=mesh:continue
        if list(get(g,'materials'))!=mats and not (write and key=='pipes' and not get(g,'materials')):continue
        old=list(get(g,'transforms'))
        if old and signature(old[0])==signature(ts[0]):matches.append(g)
    assert len(matches)<=1
    if not write:
        assert matches and not get(matches[0],'walk_collision'),key
        assert list(map(signature,get(matches[0],'transforms')))==list(map(signature,ts)),key
    elif matches:groups.remove(matches[0])
    if write:
        group=u.OrionLaunchMeshGroup()
        group.set_editor_properties(dict(mesh=mesh,materials=mats,transforms=ts,walk_collision=False,chase_row=-1))
        groups.append(group)
path=plans/'OrionOverheads.json'
# Short-range perimeter wash. Keep the lamps in the ship's existing streaming system.
lights=list(get(layout,'lights'))
wash=[(x,s*y,20065) for s in (-1,1) for x in (-71600,-70300,-69000) for y in (3470,4820)]
wash.extend([(-72450,y,20065) for y in (-2260,-1010,1010,2260)])
# The outboard wall lies at roughly 71 m. The old wash ended at 65.7 m.
wall=[(x,s*6000,20100) for s in (-1,1) for x in (-71600,-70100,-68600)]
for xyz in wash+wall:
    intensity,radius=(4100,2800) if xyz in wall else (2450,1750)
    pos=V(*xyz)
    found=[f for f in lights if (get(f,'position')-pos).length()<.1]
    assert len(found)<=1
    if not write:
        assert found and get(found[0],'intensity')==intensity and get(found[0],'radius')==radius
    elif not found:
        lamp=u.OrionLaunchLight()
        lamp.set_editor_properties(dict(position=pos,intensity=intensity,radius=radius))
        lights.append(lamp)
if write:
    layout.set_editor_property('lights',lights)
    layout.set_editor_property('mesh_groups',groups)
    assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
    path.write_text(json.dumps(report,indent=2)+'\n')
else:assert json.loads(path.read_text())==report
u.log('OVERHEAD_CHECK '+str({k:len(v) for k,v in pieces.items()}))
