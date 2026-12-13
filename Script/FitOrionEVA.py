"""Install paired EVA preparation rooms with a crew hatch and locked outer pressure wall."""
import json,unreal as u
from pathlib import Path
root=Path(u.Paths.project_dir())
a=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=a.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
src=root/'ArtSource/Assets/Orion/Hull'
ports=json.loads((src/'OuterHatches.json').read_text())
dest=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
doc=json.loads((dest/'OrionRoomIndex.json').read_text())
V=u.Vector
doors=list(layout.get_editor_property('crew_bulkhead_doors'))
signs=list(layout.get_editor_property('interior_signs'))
lights=list(layout.get_editor_property('lights'))
groups=list(layout.get_editor_property('mesh_groups'))
equipment='/Game/Models/Orion/RoomEquipment/SM_Orion'
cube=a.load_asset('/Engine/BasicShapes/Cube')
steel=a.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
navy=a.load_asset('/Game/Models/Orion/CommonRooms/M_OrionVendingNavy')
white=a.load_asset('/Game/Models/Orion/Windows/M_OrionHullLamp')
trim=a.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
assert steel and navy and white and trim
batch={}
report=[]
def at(dx,dy,dz):
    return V(cx+dx,side*(cy+dy),z+dz)
def piece(model,t,mat=None,collision=True):
    m=a.load_asset(model) if isinstance(model,str) else model
    assert m,model
    batch.setdefault((m,mat,collision),[]).append(t)
def box(x,y,b,w,d,h,mat,solid=True):
    piece(cube,u.Transform(location=at(x,y,b+h/2),scale=V(w/100,d/100,h/100)),mat,solid)
def prop(name,x,y,w,d,h,yaw=0):
    m=a.load_asset(equipment+name)
    bounds=m.get_bounds()
    e=bounds.box_extent
    t=u.Transform(rotation=u.Rotator(yaw=yaw),scale=V(w/(2*e.x),d/(2*e.y),h/(2*e.z)))
    t.translation=at(x,y,h/2)-t.transform_location(bounds.origin)
    piece(m,t)
def sign(text,y,h,sz):
    mark=u.OrionInteriorSign()
    mark.set_editor_properties(dict(text=text,size=sz,transform=u.Transform(location=at(0,y,h),rotation=u.Rotator(yaw=-90*side))))
    signs[:]=[s for s in signs if (s.get_editor_property('transform').translation-at(0,y,h)).length()>.1]
    signs.append(mark)
for d in range(4,10):
    deck=doc['decks'][str(d)]
    deck['rooms']=[r for r in deck['rooms'] if r.get('source')!='OrionEVA']
    deck['authored_room_actors']=[r for r in deck['authored_room_actors'] if not r['actor'].startswith('EVA-')]
for p in ports:
    d=p['deck']
    x,y,_=p['pos_m']
    if (d,x) not in [(4,-590),(4,-338),(5,-206),(6,-190),(7,-640),(8,401),(9,395)]:continue
    side=-1 if y<0 else 1
    lane='P' if side<0 else 'S'
    deck=doc['decks'][str(d)]
    z=deck['floor_z_cm']
    cx=x*100
    cy=abs(y)*100-940
    code=f'D{d:02d}-EVA-{lane}'+('2' if x==-338 else '1')
    # A full-width inner wall around a 174 x 210 cm opening, no collision in the sill.
    for sx in (-1,1):
        box(sx*193.5,0,0,213,20,210,steel)
        box(sx*300,315,0,20,650,320,steel)
        box(sx*287,310,113,6,586,15,navy,False)
        box(sx*287,310,272,6,586,5,white,False)
    box(0,0,210,600,20,110,steel)
    box(0,630,0,600,24,320,steel)
    box(0,315,320,620,650,18,trim)
    box(0,315,316,65,363,4,white,False)
    box(0,315,0,570,595,2,trim,False)
    for sx in (-1,1):
        box(sx*103,315,2,6,590,1,navy,False)
    for part in ('Frame','Leaf'):
        piece('/Game/Models/Orion/Hatches/SM_OrionHatch_Single_'+part,u.Transform(location=at(0,606,2),scale=V(1.16,1,1)),None,False)
    box(0,601,85,160,12,16,navy,False)
    prop('ServiceRack',-242,417,85,158,224)
    prop('ServiceRack',-242,209,85,158,224)
    prop('TransitBench',232,313,85,224,101,180)
    prop('CabinExtinguisherBox',243,520,52,62,102)
    sign('EVA AIRLOCK   /   '+code,-12,264,17)
    sign('OUTER HATCH   /   LOCKED',608,263,17)
    pos=at(0,0,105)
    doors[:]=[t for t in doors if (t.translation-pos).length()>.1]
    doors.append(u.Transform(location=pos))
    bulb=u.OrionLaunchLight()
    bulb.set_editor_properties(dict(position=at(0,315,280),intensity=1300,radius=545))
    lights[:]=[l for l in lights if (l.get_editor_property('position')-at(0,315,280)).length()>.1]
    lights.append(bulb)
    actor='EVA-'+code
    b=sorted([side*cy/100,side*(cy+630)/100])
    deck['rooms'].append(dict(code=code,name='EVA airlock',side=side,source='OrionEVA',door=[x,round(cy*side/100,3)],bounds=[x-3,b[0],x+3,b[1]],authored_room_actors=[actor],plan_status='installed',outer_hatch='locked'))
    deck['authored_room_actors'].append(dict(actor=actor,label=code+' EVA airlock',origin_cm=[cx,cy*side,z],section=layout.get_path_name(),contents=[dict(asset=equipment+n,count=k) for n,k in [('ServiceRack',2),('TransitBench',1),('CabinExtinguisherBox',1)]]))
    report.append([code,cx,cy*side,z])
assert len(report)==14
def key(t):return tuple(round(getattr(t.translation,k),1) for k in 'xyz')
for (m,mat,collision),items in batch.items():
    existing={key(t) for t in items}
    for g in groups:
        if g.get_editor_property('mesh')==m and g.get_editor_property('walk_collision')==collision and list(g.get_editor_property('materials'))==([mat] if mat else []):
            ts=[t for t in g.get_editor_property('transforms') if key(t) not in existing]
            g.set_editor_property('transforms',ts+items)
            break
    else:
        g=u.OrionLaunchMeshGroup()
        g.set_editor_properties(dict(mesh=m,materials=[mat] if mat else [],walk_collision=collision,transforms=items))
        groups.append(g)
layout.set_editor_properties(dict(mesh_groups=groups,crew_bulkhead_doors=doors,lights=lights,interior_signs=signs))
assert a.save_loaded_asset(layout,False)
(dest/'OrionRoomIndex.json').write_text(json.dumps(doc,indent=2,ensure_ascii=False)+'\n',encoding='utf8')
u.log('Airlocks installed '+str((len(report),len(doors))))
