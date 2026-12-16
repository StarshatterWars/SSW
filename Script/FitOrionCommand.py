"""Bake the upper command decks into the streamed Orion room sections."""
import unreal as u,json
from bisect import bisect_right
from pathlib import Path
root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
refs=list(layout.get_editor_property('interior_sections'))
slices=list(layout.get_editor_property('interior_frame_slices'))
bounds={s.get_editor_property('height_index'):list(s.get_editor_property('frame_boundaries')) for s in slices}
cells={tuple(getattr(r.get_editor_property('cell'),k) for k in 'xyz') for r in refs}
folder='/Game/Models/Orion/LaunchBay/InteriorSections'
path=root/'ArtSource/Assets/Orion/Hull/UpperFit.json'
units=json.loads(path.read_text())
groups={}
V=u.Vector
lights=list(layout.get_editor_property('lights'))
grid=list(layout.get_editor_property('mesh_groups'))
ops='/Game/OrionMarsOperations/Meshes/Furniture/SM_'
eq='/Game/Models/Orion/RoomEquipment/SM_Orion'
models={k:assets.load_asset(p) for k,p in dict(desk=ops+'OfficeDesk_V2',seat=ops+'ChairV4',tablet=ops+'TabletComputer',monitor='/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Bridge/Fenris_Bridge_Prop_Monitor02_001',rack=eq+'ServiceRack',bench=eq+'TransitBench',table='/Game/Models/Orion/CommonRooms/SM_OrionEnlistedTable',foot='/Game/Models/Orion/CommonRooms/SM_OrionTableMount',display=eq+'VerticalDisplay').items()}
fenris='/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Bridge/Fenris_Bridge_Prop_'
for key,name in dict(pilot='Seat01_01',glass='Monitor02_Screen_001',
                     wide='Monitor03_001',wideglass='Monitor03_Screen_001',
                     controls='InstrumentPanel03_v1_001').items():
    models[key]=assets.load_asset(fenris+name)
assert all(models.values()),models

# Forward is +X. Keep the main projector, stair and axial traffic lanes open.
def add(deck,area,fit,x,y,z,w,d):
    if not any(r['center_m']==[x,y,z] for r in units):
        units.append(dict(deck=deck,area=area,fit=fit,center_m=[x,y,z],halfsize_m=[w,d]))
for sign in (-1,1):
    for x in (60,69):
        add(2,'Bridge helm' if x==69 else 'Bridge navigation','helm',x,sign*7,165.6,3,3.6)
    add(5,'Flight planning and briefing','planning',627.75,sign*15,72,8,6.6)
    add(5,'Crew support','support',647,sign*15,72,8,6.6)

# ChairV4's measured local front is -Y. Repair the baked bridge seats about
# their bounds centers, including layouts already rotated by an earlier pass.
from math import degrees,atan2
def bridge(m,t):
    v=t.transform_location(m.get_bounds().origin)
    return v if 16560<v.z<16700 and 5200<v.x<7900 and abs(v.y)<1900 else None
desks=[v for g in grid if g.get_editor_property('mesh')==models['desk']
       for t in g.get_editor_property('transforms') if (v:=bridge(models['desk'],t))]
assert len(desks)==20
fixed=0
for g in grid:
    if g.get_editor_property('mesh')!=models['seat']:continue
    ts=list(g.get_editor_property('transforms'))
    for i,t in enumerate(ts):
        v=bridge(models['seat'],t)
        if v is None:continue
        delta=min(desks,key=lambda d:(d-v).length())-v
        assert 85<delta.length()<110
        tr=u.Transform(rotation=u.Rotator(yaw=degrees(atan2(delta.y,delta.x))+90),scale=t.scale3d)
        tr.translation=v-tr.transform_location(models['seat'].get_bounds().origin)
        ts[i]=tr
        fixed+=1
    g.set_editor_property('transforms',ts)
assert fixed==20
def section(key):
    if key in groups:return groups[key]
    name='DA_OrionRooms_'+'_'.join(('N' if n<0 else 'P')+str(abs(n)) for n in key)
    url=folder+'/'+name
    if assets.does_asset_exist(url):obj=assets.load_asset(url)
    else:
        f=u.DataAssetFactory()
        f.set_editor_property('data_asset_class',u.OrionRoomSection)
        obj=u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder,u.OrionRoomSection,f)
    if key not in cells:
        r=u.OrionRoomSectionReference()
        r.set_editor_properties(dict(cell=u.IntVector(*key),asset=obj))
        refs.append(r)
    groups[key]=(obj,list(obj.get_editor_property('rooms')))
    return groups[key]
def fit(k,x,y,z,w,d,h,yaw=0):
    # Yaw describes the intended gaze. Fenris pilots face +Y in the assembled level.
    if k=='seat':yaw+=90
    if k=='pilot':yaw-=90
    m=models[k]
    b=m.get_bounds()
    e=b.box_extent
    tr=u.Transform(rotation=u.Rotator(yaw=yaw),scale=V(w/(2*e.x),d/(2*e.y),h/(2*e.z)))
    tr.translation=V(x,y,z+h/2)-tr.transform_location(b.origin)
    prop=u.OrionQuarterProp()
    prop.set_editor_properties(dict(mesh=m,transform=tr,collision=h>=30 and k not in ("glass","wideglass")))
    items.append(prop)
def screen(x,y,z,heading,wide=False):
    # Matched housing and screen from the assembled Fenris monitor pair.
    case,glass=('wide','wideglass') if wide else ('monitor','glass')
    a,b=models[case].get_bounds().box_extent,models[glass].get_bounds().box_extent
    from math import radians,cos,sin
    fit(case,x,y,z,2*a.x,2*a.y,2*a.z,heading-90)
    setback=1.03 if wide else .59
    fit(glass,x-setback*cos(radians(heading)),y-setback*sin(radians(heading)),
        z+a.z-b.z,2*b.x,2*b.y,2*b.z,heading-90)

def meeting(x,y):
    fit('table',x,y,0,460,126,80)
    for dx in (-162,0,162):
        fit('foot',x+dx,y,0,42,57,4)
        for s in (-1,1):
            fit('seat',x+dx,y+117*s,0,62,62,100,-90*s)
            fit('tablet',x+dx,y+39*s,80,32,23,4,180 if s<0 else 0)

for section_data in units:
    x,y,z=section_data['center_m']
    side=1 if y>0 else -1
    level=int(z//4)
    if level not in bounds:
        bounds[level]=[-65000,-48000,-32500,-17000,-3900,7300,22000,32900,45000,55000]
        sl=u.OrionRoomFrameSlice()
        sl.set_editor_properties(dict(height_index=level,frame_boundaries=bounds[level]))
        slices.append(sl)
    obj,rooms=section((bisect_right(bounds[level],x*100),side,level))
    pt=V(x*100,y*100,z*100)
    rooms[:]=[r for r in rooms if (r.get_editor_property('transform').translation-pt).length()>.1]
    items=[]
    kind=section_data['fit']
    if kind=='watch':
        for dx in (-280,0,280):
            fit('desk',dx,0,0,218,85,84,90*side-90)
            fit('seat',dx,-96*side,0,62,62,100,90*side)
            screen(dx,20*side,84,90*side,section_data['deck']==3)
            fit('tablet',dx,-23*side,84,32,23,4,90*side-90)
    elif kind=='brief':
        meeting(0,0)
        if section_data['deck'] in (3,4):
            fit('desk',322,0,0,196,80,84,-90)
            screen(322,0,84,0,True)
    elif kind=='helm':
        for dy in (-145,145):
            fit('desk',55,dy,0,230,98,84,-90)
            fit('pilot',-56,dy,0,65.54,101.82,143.06,0)
            screen(77,dy,84,0,True)
            for offset in (-40,0,40):
                fit('controls',30,dy+offset,84,36,9,7,-90)
    elif kind=='planning':
        for dx in (-403,403):
            meeting(dx,80*side)
            fit('desk',dx,-414*side,0,220,96,84,-90*side-90)
            screen(dx,-430*side,84,-90*side,True)
            fit('pilot',dx,-302*side,0,66,102,143,-90*side)
    elif kind=='support':
        meeting(0,-312*side)
        for s in (-1,1):
            for dy in (-420,-232,-44):
                fit('rack',s*680,side*dy,0,104,124,210,180 if s>0 else 0)
            fit('bench',s*510,265*side,0,80,204,96,180 if s>0 else 0)
            fit('desk',s*402,0,0,218,85,84,-90*side-90)
            screen(s*402,-19*side,84,-90*side)
            fit('seat',s*402,96*side,0,62,62,100,-90*side)
    elif kind=='observe':
        for dx in (-248,0,248):
            fit('bench',dx,0,0,80,204,96,90*side)
        if section_data['deck']==1:
            for dx in (-124,124):
                fit('foot',dx,90*side,0,82,45,4)
                fit('display',dx,90*side,4,72,30,156,-90*side)
    elif kind=='relay':
        for dx in (-282,-140,140,282):
            fit('rack',dx,0,0,104,124,210,90*side)
        fit('display',0,0,0,92,31,185,90*side)
    assert items,kind
    for item in items:
        m=item.get_editor_property('mesh')
        t=item.get_editor_property('transform')
        b=m.get_bounds()
        for sx in (-1,1):
            for sy in (-1,1):
                v=t.transform_location(b.origin+b.box_extent*V(sx,sy,0))
                assert all(abs(c)<=100*e+1 for c,e in zip((v.x,v.y),section_data['halfsize_m'])),(kind,m.get_name(),v)
    p=u.OrionQuartersPlacement()
    p.set_editor_properties(dict(room_class=u.OrionOfficerQuarters,transform=u.Transform(location=pt),furnishings=items))
    rooms.append(p)
    section_data['section']=obj.get_name()
    section_data['props']=len(items)
    bulb=u.OrionLaunchLight()
    at=pt+V(0,0,350)
    bulb.set_editor_properties(dict(position=at,intensity=1660,radius=905))
    lights[:]=[b for b in lights if (b.get_editor_property('position')-at).length()>.1]
    if z!=72:lights.append(bulb)  # Deck 5 already has two lights per room.
# The third bridge tier has an inset skin 131 cm above the base floor.
# Raise a central operations platform to its sill with eight steps at each end.
mat=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
cube=assets.load_asset('/Engine/BasicShapes/Cube')
steps=[u.Transform(location=V(3900,0,14477.5),scale=V(80,68,1.35))]
for sign in (-1,1):
    for i in range(1,9):
        h=135*i/8
        steps.append(u.Transform(location=V(3900+sign*(4400-(i-.5)*50),0,14410+h/2),scale=V(.5,68,h/100)))
grid=[g for g in grid if not (g.get_editor_property('mesh')==cube and len(g.get_editor_property('transforms'))==17 and (g.get_editor_property('transforms')[0].translation-steps[0].translation).length()<.1)]
platform=u.OrionLaunchMeshGroup()
platform.set_editor_properties(dict(mesh=cube,transforms=steps,materials=[mat],walk_collision=True))
grid.append(platform)
for obj,rooms in groups.values():
    obj.set_editor_property('rooms',rooms)
    assert assets.save_loaded_asset(obj,False)
    u.log('UpperSection '+obj.get_name())
layout.set_editor_properties(dict(interior_sections=refs,interior_frame_slices=slices,lights=lights,mesh_groups=grid))
assert assets.save_loaded_asset(layout,False)
path.write_text(json.dumps(units,indent=2)+'\n')
u.log('UpperFit done '+str((len(units),sum(r['props'] for r in units))))
