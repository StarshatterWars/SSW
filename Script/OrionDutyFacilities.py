"""Bake public break rooms and single-occupancy heads from checked deck-plan sites."""
from pathlib import Path
import json,unreal as u
root=Path(u.Paths.project_dir())
plans=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
sites=json.loads((plans/'OrionDutyFacilities.json').read_text())
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
get=lambda o,k:o.get_editor_property(k)
V=u.Vector
vending_only='-FitVendingOnly' in u.SystemLibrary.get_command_line().split()
write='-FitDutyFacilities' in u.SystemLibrary.get_command_line().split()
groups=list(get(layout,'mesh_groups'))
doors=list(get(layout,'crew_bulkhead_doors'))
signs=list(get(layout,'interior_signs'))
lights=list(get(layout,'lights'))
cube='/Engine/BasicShapes/Cube'
eq='/Game/Models/Orion/RoomEquipment/SM_Orion'
common='/Game/Models/Orion/CommonRooms/SM_Orion'
steel='/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel'
trim='/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal'
cache={}
def asset(path):
    if path not in cache:cache[path]=u.load_asset(path)
    assert cache[path],path
    return cache[path]
batches={}
def pos(x,y,z):return V(cx+s*x,cy+s*y,floor+z)
def put(path,x,y,z,w,d,h,angle=0,mat='',solid=True):
    m=asset(path)
    b=m.get_bounds()
    t=u.Transform(rotation=u.Rotator(yaw=yaw+angle),scale=V(w,d,h)/(b.box_extent*2))
    t.translation=pos(x,y,z+h/2)-t.transform_location(b.origin)
    batches.setdefault((path,mat,solid),[]).append(t)
def wall(x,y,z,w,d,h,mat=steel,solid=True):
    put(cube,x,y,z,w,d,h,0,mat,solid)
def sign(text,at,angle):
    sig=u.OrionInteriorSign()
    sig.set_editor_properties(dict(text=u.Text(text),size=10.,transform=u.Transform(location=at,rotation=u.Rotator(yaw=angle))))
    labels.append(sig)
def light(at,intensity,radius):
    lamp=u.OrionLaunchLight()
    lamp.set_editor_properties(dict(position=at,intensity=intensity,radius=radius))
    fixtures.append(lamp)
mounts,labels,fixtures=[],[],[]
for r in sites:
    deck,s=r['deck'],r['side']
    cx,cy,floor=r['sill_cm']
    yaw=0 if s>0 else 180
    head=r['type']=='Head'
    half=240 if head else 300
    # 18 cm shell, 1.74 m clear opening and a separate pocket on each side.
    for direction in (-1,1):
        wall(direction*(half-9),265,0,18,548,290)
        wall(direction*(half-18+87)/2,0,0,half-18-87,18,290)
    wall(0,530,0,2*half-36,18,290)
    wall(0,0,210,174,18,80)
    wall(0,265,290,half*2,548,7,trim,False)
    wall(0,-11,221,222,4,44,trim,False)
    sign(r['id']+'\n'+r['type'].upper(),pos(0,-14,243),yaw-90)
    mounts.append(u.Transform(location=pos(0,0,105),rotation=u.Rotator(yaw=yaw)))
    light(pos(0,258,264),2450,790)
    light(pos(0,-104,246),580,420)
    if head:
        # Offset privacy baffle separates the pan from the door sightline.
        wall(-109,250,0,226,18,210)
        put('/Game/OrionMarsOperations/Meshes/Bathroom/SM_Toilet',-112,471,0,60,70,77,180)
        put('/Game/SciFiOrionMarsLivingQuarters/Meshes/BedroomMeshes/SM_BathShowerSink',151,475,0,65,56,88)
        put(common+'WasteBin',72,476,0,52,52,82)
    else:
        # Front faces of the Fenris modules point along +X. Rotate toward the hall.
        wall(206,-24,0,108,30,186,eq.replace('SM_Orion','M_OrionGraphite'))
        z=14
        for tier in range(2):
            for suffix,h in (('11',23),('09',14),('05',27),('02',12)):
                put('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Engineering/Fenris_Engineering_Prop_ServerRack'+suffix+'_001',
                    206,-38,z,12,98,h-.5,-90,solid=False)
                z+=h
        put(eq+'GalleySink',-199,472,0,126,76,94)
        put(eq+'GalleyRange',-57,472,0,140,78,94)
        put(common+'CoffeeStation',82,472,0,69,98,176,90)
        put(common+'WasteBin',191,472,0,52,52,82)
        for y,kind in ((116,'Drinks'),(232,'Rations'),(348,'Drinks')):
            put(common+'Vending'+kind,233,y,0,92,72,192,-90)
        for y in (105,343):
            put(eq+'TransitBench',-173,y,0,64,160,86,90 if y<200 else -90)
        put(common+'TableMount',-173,224,0,45,58,5)
        put(common+'EnlistedTable',-173,224,5,170,74,75)
for s in (-1,1):
    for x,direction in ((-70300,1),(-69900,-1)):
        for y in (1100,2400):
            name=('WATCH BRIEFING' if x==-70300 else 'MISSION PLANNING') if y==1100 else ('SIGNALS' if x==-70300 else 'FLEET COORDINATION')
            sign('D02 F10\n'+name,V(x+direction*28,y*s,19964),0 if direction>0 else 180)
def equal(a,b):
    return (a.translation-b.translation).length()<.2 and (a.scale3d-b.scale3d).length()<.01 and (a.rotation.rotator().get_forward_vector()-b.rotation.rotator().get_forward_vector()).length()<.01
for (path,mat,solid),ts in batches.items():
    if vending_only and path!=common+'VendingDrinks':continue
    m=asset(path)
    found=[g for g in groups if get(g,'mesh')==m and get(g,'transforms') and equal(get(g,'transforms')[0],ts[0])]
    assert len(found)<=1
    if vending_only:
        # Extend the existing ISM in place, retaining newer walls, lighting and signs.
        assert len(found)==1 and solid and get(found[0],'walk_collision')
        current=get(found[0],'transforms')
        assert len(ts)==64 and len(current) in (32,64)
        expected=ts[::2] if len(current)==32 else ts
        assert all(equal(a,b) for a,b in zip(current,expected))
        if len(current)==32:
            found[0].set_editor_property('transforms',ts)
            layout.set_editor_property('mesh_groups',groups)
            assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
        u.log('VENDING checked '+str(len(ts))+' drinks units across 14 decks')
    elif write:
        if found:groups.remove(found[0])
        g=u.OrionLaunchMeshGroup()
        g.set_editor_properties(dict(mesh=m,materials=[asset(mat)] if mat else [],walk_collision=solid,transforms=ts,chase_row=-1))
        groups.append(g)
    else:
        actual=get(found[0],'transforms')
        assert len(actual)==len(ts) and all(equal(a,b) for a,b in zip(actual,ts)) and get(found[0],'walk_collision')==solid
for dst,src,key in ((doors,mounts,None),(signs,labels,'transform'),(lights,fixtures,'position')):
    if vending_only:break
    def address(o):
        v=get(o,key) if key else o
        return tuple(round(x,1) for x in (v if key=='position' else v.translation).to_tuple())
    bypos={address(o):o for o in dst}
    for o in src:
        prev=bypos.get(address(o))
        if prev is not None:
            if key=='position':assert get(prev,'intensity')==get(o,'intensity')
            elif key:assert str(get(prev,'text'))==str(get(o,'text'))
            else:assert equal(o,prev)
        else:
            assert write,address(o)
            dst.append(o)
if write:
    layout.set_editor_properties(dict(mesh_groups=groups,crew_bulkhead_doors=doors,interior_signs=signs,lights=lights))
    assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
u.log(f'HEAD_CHECK facilities={len(sites)} doors={len(mounts)} signs={len(labels)} lights={len(fixtures)} groups={len(batches)}')
