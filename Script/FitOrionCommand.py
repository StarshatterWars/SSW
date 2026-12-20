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
options=u.SystemLibrary.get_command_line().split()
watch_only='-OrionWatchOnly' in options
core_only='-OrionCoreOnly' in options
assert not (watch_only and core_only)
preview='-OrionCommandPreview' in options
groups={}
V=u.Vector
lights=list(layout.get_editor_property('lights'))
grid=list(layout.get_editor_property('mesh_groups'))
ops='/Game/OrionMarsOperations/Meshes/Furniture/SM_'
eq='/Game/Models/Orion/RoomEquipment/SM_Orion'
models={k:assets.load_asset(p) for k,p in dict(desk=ops+'OfficeDesk_V2',seat=ops+'ChairV4',tablet=ops+'TabletComputer',monitor='/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Bridge/Fenris_Bridge_Prop_Monitor02_001',rack=eq+'ServiceRack',bench=eq+'TransitBench',table='/Game/Models/Orion/CommonRooms/SM_OrionEnlistedTable',foot='/Game/Models/Orion/CommonRooms/SM_OrionTableMount',display=eq+'VerticalDisplay').items()}
for key,suffix in [('liner','InnerOfficeWalls/SM_InterWall_Side_Full_Solid'),
                   ('ops','ControlDesk/SM_ControlDeskStriaght'),
                   ('input','ControlDesk/SM_ControlPanel_A')]:
    models[key]=assets.load_asset('/Game/OrionMarsOperations/Meshes/'+suffix)
    assert models[key]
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

# Banks around the plot face across the ship. Forward operators retain an
# unobstructed centreline between the entry, projector and flight stations.
for sign in (-1,1):
    for x,y in ((30,7.8),(40,6.0),(49,5.6)):
        add(2,'Combat information centre','plot',x,sign*y,165.6,3.6,2.5)
    for x in (35,46):
        add(2,'Flight control and signals','wing',x,sign*14,165.6,3.7,2.6)
    for x in (16,39,62):
        add(3,'Fleet coordination','plot',x,sign*5.5,145.45,3.6,2.5)
    for x in (-598,-566,-534,-502,-392,-360,-328,-296):
        add(4,'Watch supervisors','plot',x,sign*4.9,109,3.6,2.5)

    # Paired watch consoles between the supervisors and the relay banks.
    # Leave the centre 5 m clear for the bridge and Ops through routes.
    for x in (-606,-590,-574,-558,-542,-526,-510,-494,-400,-384,-368,-352,-336,-320,-304,-288):
        add(4,'Watch coordination','wing',x,sign*15.2,109,3.6,2.5)
    for x in (-586,-550,-518,-376,-344,-312):
        add(4,'Section control','plot',x,sign*4.9,109,3.6,2.5)
    for x in (6,27,51,72):
        add(3,'Fleet watch','wing',x,sign*5.5,145.45,3.6,2.5)
    for x in (6,22,39,56,72):
        add(3,'Signals consoles','wing',x,sign*17.5,145.45,3.6,2.5)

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

# Relocate the first watch desk aft of the approach from frame 580.
for entry in units:
    x,y,z=entry['center_m']
    if entry['area']=='Section control' and x==-582:
        _,rows=section((bisect_right(bounds[int(z//4)],x*100),1 if y>0 else -1,int(z//4)))
        rows[:]=[r for r in rows if (r.get_editor_property('transform').translation-V(x*100,y*100,z*100)).length()>.1]
        lights[:]=[b for b in lights if (b.get_editor_property('position')-V(x*100,y*100,z*100+350)).length()>.1]
units[:]=[r for r in units if not (r['area']=='Section control' and r['center_m'][0]==-582)]

selected=set()
for section_data in units:
    x,y,z=section_data['center_m']
    if core_only and (x,y,z)!=(-558,20,109):
        continue
    if (x,y,z)==(-558,20,109) and not watch_only:
        section_data.update(area='Computer core',fit='core')
    if ((section_data['area']=='Aft watch' and abs(y)==22) or
        (section_data['area']=='Fleet operations' and abs(y)==11 and x in (22,56))):
        section_data['fit']='signals'
        selected.add(section_data['section'])
    elif section_data['area']=='Aft watch' and abs(y)==12:
        selected.add(section_data['section'])
    elif core_only:
        selected.add(section_data['section'])
    elif watch_only:
        continue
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
    if kind=='core':
        # The Fenris animated status lamps sit on local +X. Rotate the
        # banks towards the 1.5 m service lane. One collider per bank.
        engineering=fenris.replace('Bridge','Engineering')+'ServerRack'
        blades=(('11',23),('09',14),('05',27),('02',12))
        for n,_ in blades:
            models[n]=assets.load_asset(engineering+n+'_001')
            assert models[n],n
        models['case']=assets.load_asset('/Engine/BasicShapes/Cube')
        graphite=assets.load_asset('/Game/Models/Orion/RoomEquipment/M_OrionGraphite')
        assert graphite
        for bank in (-1,1):
            fit('case',0,bank*121,0,748,78,240)
            items[-1].set_editor_property('materials',[graphite])
            for column in range(6):
                base=6
                for tier in range(3):
                    for n,h in blades:
                        fit(n,(column-2.5)*124,bank*106,base,62,123,h-.4,-90*bank)
                        items[-1].set_editor_property('collision',False)
                        base+=h
                assert base==234
    elif kind=='signals':
        # Leave both ends open for the command watch. No cargo cages beside operators.
        gaze=-90*side
        for sign in (-1,1):
            dx=sign*155
            fit('foot',dx,-15*side,0,172,48,5)
            fit('desk',dx,0,5,196,94,74,gaze-90)
            fit('pilot',dx,91*side,0,70,100,136,gaze)
            screen(dx,-18*side,79,gaze,True)
            for offset in (-39,0,39):
                fit('controls',dx+offset,33*side,79,36,16,4,gaze-90)
    elif kind in ('plot','wing'):
        # Low, paired Fenris displays with deck plates and a shared central panel.
        gaze=-90*side if kind=='plot' else 90*side
        direction=1 if gaze>0 else -1
        for dx in (-138,138):
            fit('foot',dx,0,0,204,87,5)
            fit('desk',dx,0,5,232,96,85,gaze-90)
            fit('pilot',dx,-112*direction,0,70,100,136,gaze)
            screen(dx,18*direction,90,gaze,True)
            for shift in (-42,0,42):
                fit('controls',dx+shift,-23*direction,90,38,16,6,gaze-90)
        fit('display',0,0,0,34,42,119,gaze-90)
    elif kind=='watch':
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
    if section_data['area']=='Aft watch':
        # Fit a wall console on the end opposite the shared cross passage.
        end=-1 if x==-709 else 1
        section_data['halfsize_m']=[10,3]
        section_data['function']=('Watch briefing' if end<0 else 'Mission planning') if kind=='brief' else ('Signals' if end<0 else 'Fleet coordination')
        fit('liner',end*985,0,0,6,368,268,180 if end>0 else 0)
        items[-1].set_editor_properties(dict(collision=False,materials=[assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')]))
        fit('ops',end*935,0,0,71,200,111,180 if end>0 else 0)
        if kind=='signals':
            for shift in (-155,155):
                fit('input',shift,-28*side,79,18,15,1.6,180 if side<0 else 0)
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
    # Replace previous fixtures in place. One broad light per group, with
    # overlapping edge coverage on the main circulation lanes.
    bulb=u.OrionLaunchLight()
    at=pt+V(0,0,350)
    lights[:]=[b for b in lights if (b.get_editor_property('position')-at).length()>.1]
    if z!=72:
        bulb.set_editor_properties(dict(position=at,intensity=4200 if section_data['area']=='Aft watch' else (9400 if kind!='relay' else 7200),
                                        radius=1360 if kind!='relay' else 1110))
        lights.append(bulb)
# Keep the middle of gallery crossings and the command plot legible.
fills=[]
for s in (-1,1):
    fills.extend([(x,s*5,204.5) for x in (-713,-701,-689)])
    fills.extend([(x,s*5,197) for x in (-713,-701,-689)])
    fills.extend([(x,s*27,173.6) for x in (21,39,57,75)])
    fills.extend([(x,s*14,165.6) for x in (58,71)])
    fills.extend([(x,s*15,72) for x in (627.75,647)])
fills.extend([(x,0,173.6) for x in (18,81)])
fills.extend([(x,0,165.6) for x in (20,49,76)])
# The dorsal passage is on the bridge sill, one tier above fleet ops.
fills.extend([(x,0,165.6) for x in range(-665,14,14)])
fills.extend([(x,0,145.45) for x in (4,28,51,74)])
fills.extend([(x,0,109) for x in (-613,-582,-550,-518,-406,-376,-344,-312)])
for x,y,z in fills:
    pt=V(100*x,100*y,100*z+(276 if z==72 else 338))
    lamp=next((b for b in lights if (b.get_editor_property('position')-pt).length()<.2),None)
    if lamp is None:
        lamp=u.OrionLaunchLight()
        lights.append(lamp)
    lamp.set_editor_properties(dict(position=pt,intensity=8400,radius=1275))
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
# Deck 13 fighter apron. Reuse the existing fixture grid, with overlapping
# pools along the tow route. Do not change the launch tunnel or alert lights.
apron = []
for lamp in lights:
    c=lamp.get_editor_property('position')
    if (66800 <= c.x <= 71400 and 4400 <= abs(c.y) <= 7600 and -1710 <= c.z <= -1650
            and not lamp.get_editor_property('alert_light')
            and lamp.get_editor_property('intensity') in (3850,4300,15750)):
        lamp.set_editor_properties(dict(intensity=15750,radius=1440))
        apron.append(c)
assert any(abs(c.x-69150)<1 and abs(c.y-7500)<1 for c in apron)
# High cross-lighting reaches the parked aircraft above the low service grid.
for sign in (-1,1):
    for x in (68200,69900):
        for y in (1650,3650,5350):
            pos=V(x,sign*y,-1190)
            lamp=next((b for b in lights if (b.get_editor_property('position')-pos).length()<.2),None)
            if lamp is None:
                lamp=u.OrionLaunchLight()
                lights.append(lamp)
            lamp.set_editor_properties(dict(position=pos,intensity=82000,radius=2190))
u.log('Apron fixtures '+str(len(apron)))
if watch_only or core_only:
    assert len(selected)==(1 if core_only else 4)
    assert {obj.get_name() for obj,rooms in groups.values()}==selected
for obj,rooms in groups.values():
    if preview:continue
    obj.set_editor_property('rooms',rooms)
    assert assets.save_loaded_asset(obj,False)
    u.log('UpperSection '+obj.get_name())
if not preview:
    if not (watch_only or core_only):
        layout.set_editor_properties(dict(interior_sections=refs,interior_frame_slices=slices,lights=lights,mesh_groups=grid))
        assert assets.save_loaded_asset(layout,False)
    path.write_text(json.dumps(units,indent=2)+'\n')
u.log('UpperFit done '+str((len(units),sum(r['props'] for r in units))))
