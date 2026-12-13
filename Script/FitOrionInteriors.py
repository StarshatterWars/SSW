"""Fit the service rooms in the baked Orion layout, preserving existing furnishings."""
import unreal as u,json
from pathlib import Path
root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
data=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionDeckPackPlacement.json').read_text())
floors={'12':-654.1747139,'13':-2034.1747139,'14':-5500.}
sections=[]
for ref in layout.get_editor_property("interior_sections"):
    cell=ref.get_editor_property("cell")
    suffix="_".join(("N" if n<0 else "P")+str(abs(n)) for n in (cell.x,cell.y,cell.z))
    obj=assets.load_asset("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_"+suffix)
    assert isinstance(obj,u.OrionRoomSection),ref
    sections.append((obj,"rooms",list(obj.get_editor_property("rooms"))))
sections.append((layout,"officer_quarters",list(layout.get_editor_property("officer_quarters"))))

LIVING = '/Game/SciFiOrionMarsLivingQuarters/Meshes/'
OPS = '/Game/OrionMarsOperations/Meshes/'
LOCKER = LIVING+'BedroomMeshes/SM_BedroomCloset'
DESK = OPS+'Furniture/SM_OfficeDesk_V2'
CHAIR = LIVING+'FurnitureMeshes/SM_Chair_Dinning'
def fitted_prop(path, x, y, z, dx, dy, dz, yaw=0, material=None):


    mesh = u.load_asset(path)
    assert mesh, path
    bounds = mesh.get_bounds()
    sx,sy = (dy,dx) if yaw%180 == 90 else (dx,dy)
    e = bounds.box_extent
    scale = u.Vector(sx/(2*e.x),sy/(2*e.y),dz/(2*e.z))
    transform = u.Transform(rotation=u.Rotator(yaw=yaw),scale=scale)
    transform.translation = u.Vector(x,y,z+dz/2)-transform.transform_location(bounds.origin)
    prop = u.OrionQuarterProp()
    prop.set_editor_property('mesh',mesh)
    prop.set_editor_property('transform',transform)
    prop.set_editor_property('collision',True)
    if material:
        prop.set_editor_property('materials',[material]*len(mesh.get_editor_property('static_materials')))
    return prop


BASE='/Game/Models/Orion/RoomEquipment/SM_Orion'
options={
 'locker':(LOCKER,82,132,208),
 'seat':(BASE+'TransitBench',64,160,86),
 'console':(BASE+'StraightConsole',90,154,115),
 'rack':(BASE+'ServiceRack',102,145,190),
 'bench':(BASE+'FlightMaintenanceBench',112,155,95),
 'desk':(DESK,145,75,84),
 'chair':(CHAIR,53,55,95)
}
def box(prop):
    b=prop.get_editor_property('mesh').get_bounding_box()
    t=prop.get_editor_property('transform')
    pts=[t.transform_location(u.Vector(x,y,z)) for x in (b.min.x,b.max.x) for y in (b.min.y,b.max.y) for z in (b.min.z,b.max.z)]
    return (min(p.x for p in pts),min(p.y for p in pts),max(p.x for p in pts),max(p.y for p in pts))

def free(rect,occupied):
    x,y,a,b=rect
    return all(x>=k+16 or a<=i-16 or y>=l+16 or b<=j-16 for i,j,k,l in occupied)


import collections
from pathlib import Path
plan_dir=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
index=json.loads((plan_dir/'OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
COMMON='/Game/Models/Orion/CommonRooms/SM_Orion'
options.update(table=(COMMON+'MessTable',158,82,76),counter=(COMMON+'MessServingLine',276,72,97),
    drinks=(COMMON+'MessDrinkStation',95,65,160),range=(BASE+'GalleyRange',140,78,94),
    sink=(BASE+'GalleySink',126,76,94),sofa=(LIVING+'FurnitureMeshes/SM_Sofa_LoveSeat_V008',160,82,95),
    coffee=(LIVING+'FurnitureMeshes/SM_CoffeeTable_A',110,55,48))
steel=u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
accent=u.load_asset('/Game/Models/Orion/CommonRooms/M_OrionVendingNavy')
def prop(kind,x,y,yaw=0):
    path,w,d,h=options[kind]
    return fitted_prop(path,x,y,0,w,d,h,yaw)
def group_table(x,y):
    # SM_Chair_Dinning faces local -X. Seat two per long side facing across the table.
    return [prop('table',x,y)]+[prop('chair',x+dx,y+dy,90 if dy>0 else -90)
        for dx in (-42,42) for dy in (-86,86)]
options.update(urn=(COMMON+'CoffeeStation',98,68.9,175.8),return_unit=(COMMON+'TrayReturn',110,62.2,137.2),bin=(COMMON+'WasteBin',52,52,81.9))
stainless=u.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')
assert stainless
def lettering(name,*args):
    text=fitted_prop(COMMON+name,*args)
    text.set_editor_property('collision',False)
    return text

def mess(deck,previous):
    # A separate galley spans the rear. Staff enter on the right, service through a hatch.
    small=deck==11
    width,partition,back={9:(890,763,1090),10:(1140,714,1040),11:(434,636,945)}[deck]
    result=[]
    def panel(a,b,z,h,mat):
        result.append(fitted_prop('/Engine/BasicShapes/Cube',(a+b)/2,partition,z,b-a,12,h,0,mat))
    panel(-width,-274,0,310,steel)
    panel(-274,-156,0,81,accent)
    panel(-274,-156,138,172,steel)
    panel(-156,-149,0,310,steel)
    panel(149,width-145,0,310,steel)
    result.extend([prop('return_unit',-215,partition-35,90),prop('bin',-315,partition-41,90)])
    for x in ((-240,240) if small else (-665,665)):
        y=-350 if small else 12
        result.append(prop('drinks',x,y,-90))
        result.append(fitted_prop(COMMON+'ColdSign',x,y-19,159,92,5.5,57,-90))
    if small:
        result.append(prop('urn',0,-350,-90))
        result.append(fitted_prop(COMMON+'HotSign',0,-369,175,92,5.5,57,-90))
        result.append(lettering('Duty',0,-410,246,699,1.2,58,-90))
    else:
        result.append(fitted_prop(COMMON+'CoffeeStation',width-52,321,0,68.9,98,175.8))
        result.append(fitted_prop(COMMON+'HotSign',width-33,321,175,5.5,92,57))
        result.append(lettering('Crew' if deck==9 else 'Watch',-width+9,322,210,1.2,675,52,180))
    # Dark backplates for the carrier's cyan compartment and sanitation signs.
    for x,z,length,height in [(0,270,294,44),(0,222,272,31),(width-72,253,139,54),
                              (-215,157,118,28),(213,150,112,31)]:
        result.append(fitted_prop('/Engine/BasicShapes/Cube',x,partition-8,z-height/2,length,3,height,0,accent))
    panel(-149,149,0,89,accent)
    panel(-149,149,205,105,steel)
    panel(width-145,width,214,96,accent)
    result.append(prop('counter',0,partition-46))
    for kind,x in [('range',-65),('sink',-225),('bench',80),('rack',222)]:
        result.append(prop(kind,x,back-87,180))
    if not small:
        for sign in (-1,1):
            result.extend([prop('rack',sign*482,back-90),prop('bench',sign*670,back-90)])
    for x in ([80] if small else [-670,80,670]):
        result.append(fitted_prop('/Engine/BasicShapes/Cube',x,back-(87 if x==80 else 90),95,115,157,3,0,stainless))
    for f in result:
        mesh=f.get_editor_property('mesh')
        name=mesh.get_name()
        if name in ('SM_OrionGalleySink','SM_OrionFlightMaintenanceBench','SM_OrionMessServingLine','SM_OrionTrayReturn','SM_OrionGalleyRange'):
            mats=list(mesh.get_editor_property('static_materials'))
            f.set_editor_property('materials',[stainless if ('titanium' in str(slot.get_editor_property('material_slot_name')).lower() or 'steel' in str(slot.get_editor_property('material_slot_name')).lower() or len(mats)==1) else slot.get_editor_property('material_interface') for slot in mats])
    for x in ([0] if small else [-520,-224,224,520] if deck==10 else [-385,385]):
        for y in ((-70,235) if small else (126,454)):
            if deck==10:
                result.append(prop('table',x,y))
                for dx in (-48,48):
                    result.append(fitted_prop(COMMON+'TableMount',x+dx,y,0,42,57,4.25))
                offsets=(-42,42)
            else:
                result.append(fitted_prop(COMMON+'EnlistedTable',x,y,0,600 if small else 452,88,77.05))
                offsets=range(-246,247,82) if small else range(-168,169,84)
            for dx in offsets:
                for sign in (-1,1):
                    result.append(fitted_prop(COMMON+'MessSeat',x+dx,y+86*sign,0,48.5,48.55,91.5,90*sign))
    if small:
        # Re-seat original place settings and food on the new table and counter surfaces.
        mugs=food=0
        for f in previous:
            mesh=f.get_editor_property('mesh')
            name=mesh.get_name()
            if name=='SM_OrionWatchMug':
                x=(-190,190)[mugs//4%2]+(-49 if mugs%2 else 49)
                y=(-70,235)[(mugs//2)%2]
                z=77.05
                mugs+=1
            elif name in ('SM_Bread','SM_Apple','SM_Orange','SM_Meat_Steak_Grilled','SM_cabbage-head'):
                x,y,z=-100+food*50,partition-46,97
                food+=1
            else:continue
            tr=f.get_editor_property('transform')
            b=mesh.get_bounding_box()
            at=tr.transform_location(u.Vector(0,0,b.min.z))
            tr.translation=tr.translation+u.Vector(x,y,z)-at
            f.set_editor_property('transform',tr)
            result.append(f)
    return result

def furnish(r,t,items,deck):
    name=r['name'].lower()
    if name in ('crew mess','mess section','officers mess') and r['code']!='11-P-OM01':
        return mess(deck,items)
    if any(k in name for k in ('medbay','triage','quarters','heads','communal','rec deck','club','mess','berths','locker room','recreation lockers')):return items
    if not r.get('bounds'):return items
    a,b,c,d=(v*100 for v in r['bounds'])
    side=r['side']
    origin=t.translation
    lo,hi=sorted(((a-origin.x)*side,(c-origin.x)*side))
    front,back=sorted(((b-origin.y)*side,(d-origin.y)*side))
    if min(hi-lo,back-front)<600:return items
    occupied=[box(f) for f in items]
    cross=deck==11 and 'D11-F' in r['code'] and 'F00' not in r['code']
    door=(r['door'][1]*100-origin.y)*side
    if cross:occupied.append((lo,door-106,hi,door+106))
    else:occupied.append((-120,front,120,back))
    social=any(k in name for k in ('bar','lounge','quiet','support','services','crew admin','training','briefing','planning','office','records'))
    storage=any(k in name for k in ('store','cargo','spares','receiving','issue','supply'))
    lab='research' in name
    for sign,radius in [(s,d) for s in (-1,1) for d in ([240,555] if deck>=11 else [365])]:
        edge=(hi if sign>0 else -lo)
        offset=sign*min(radius,edge-145)
        for j,mid in enumerate((front+190,back-190,(front+back)/2)):
            if social and ('lounge' in name or 'quiet' in name or 'bar' in name) and j==0:
                cluster=[prop('sofa',offset,mid-34),prop('coffee',offset,mid+82)]
            elif social and j<2 and 'quiet' not in name:
                cluster=group_table(offset,mid)
            elif storage:
                cluster=[prop('rack' if j!=2 else 'bench',offset,mid,-90*sign)]
            elif social:
                cluster=[prop('seat' if j!=1 else 'locker',offset,mid,-90*sign)]
            else:
                cluster=[prop(('console' if lab else 'bench','rack','console')[j],offset,mid,-90*sign)]
            rects=[box(f) for f in cluster]
            if all(x>lo+32 and y>front+32 and xx<hi-32 and yy<back-32 and free((x,y,xx,yy),occupied) for x,y,xx,yy in rects):
                items.extend(cluster)
                occupied.extend(rects)
    return items

def signature(items):
    return [(f.get_editor_property('mesh').get_path_name(),tuple(round(val,3) for v in (t.translation,t.scale3d,t.rotation) for val in (v.x,v.y,v.z))) for f in items for t in [f.get_editor_property('transform')]]
report=[]
changes={}
by_pos={}
for obj,key,group in sections:
    for placement in group:
        v=placement.get_editor_property('transform').translation
        by_pos[tuple(round(c) for c in (v.x,v.y,v.z))]=(obj,key,group,placement)
for deck in (11,12,13,14,6,7,8,9,10):
    d=index[str(deck)]
    actors={a['actor']:a for a in d['authored_room_actors']}
    for r in d['rooms']:
        if r.get('sublevel') or r.get('source')=='OrionRecreation':continue
        squadron=r['name'].endswith(' Squadron Bar')
        if globals().get('MESS_ONLY') and not (r.get('galley') or squadron):continue
        if not r.get('authored_room_actors'):continue
        a=actors[r['authored_room_actors'][0]]
        pos=tuple(round(c) for c in a['origin_cm'])
        if pos not in by_pos:
            u.log('UnmatchedRoom '+r['code'])
            continue
        obj,key,group,p=by_pos[pos]
        if p.get_editor_property('unfurnished'):
            u.log('UnfurnishedRoom '+r['code'])
            continue
        items=list(p.get_editor_property('furnishings'))
        if not items:items=list(u.get_default_object(p.get_editor_property('room_class')).get_editor_property('furnishings'))
        before=signature(items)
        if squadron:
            name=r['name'].split()[0]
            new=[f for f in items if f.get_editor_property('mesh').get_name()!='SM_Orion'+name]
            new.append(lettering(name,231,86,226,914,1.2,53,-90))
        else:
            new=furnish(r,p.get_editor_property('transform'),items,deck)
        counts=collections.Counter(f.get_editor_property('mesh').get_name() for f in new)
        report.append(dict(deck=deck,code=r['code'],name=r['name'],before=len(before),after=len(new),meshes=counts))
        report[-1]['contents']=dict(collections.Counter(f.get_editor_property('mesh').get_path_name() for f in new))
        report[-1]['section']=obj.get_path_name()
        if before!=signature(new):
            p.set_editor_property('furnishings',new)
            changes[obj.get_path_name()]=(obj,key,group)
if globals().get('MESS_ONLY'):
    assert len(report)==17
    updated={r['code']:r for r in report}
    report=[updated.get(r['code'],r) for r in json.loads((root/'Saved/OrionFit.json').read_text())]
(root/'Saved/OrionFit.json').write_text(json.dumps(report,indent=2))
u.log('FitSummary '+str(len(report))+' rooms '+str(len(changes))+' assets')
if globals().get('APPLY',False):
    for obj,key,group in changes.values():
        obj.set_editor_property(key,group)
        assert assets.save_loaded_asset(obj,False)
        u.log('FitSaved '+obj.get_path_name())
