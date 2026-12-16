"""Bake Deck 11 aft industrial galleries into Orion's streamed room sections."""
import json
from bisect import bisect_right
from pathlib import Path
import unreal as u

def bake():
    base=Path(u.Paths.project_dir())/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
    plan=base/'OrionD11Aft.json'
    assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
    load=assets.load_asset
    layout=load('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
    refs=list(layout.get_editor_property('interior_sections'))
    bounds=next(list(i.get_editor_property('frame_boundaries')) for i in layout.get_editor_property('interior_frame_slices') if i.get_editor_property('height_index')==-1)
    z=json.loads((base/'OrionRoomIndex.json').read_text())['decks']['11']['floor_z_cm']
    V=u.Vector
    cube=load('/Engine/BasicShapes/Cube')
    steel=load('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
    vent=load('/Game/Models/Orion/LaunchBay/Briefing/M_BriefingWallVent')
    trim=load('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
    lens=load('/Game/Models/Orion/Corridors/M_OrionCeilingLens_Emissive')
    rack=load('/Game/Models/Orion/RoomEquipment/SM_OrionServiceRack')
    flange=load('/Game/Models/Orion/CommonRooms/SM_OrionTableMount')
    pipe=load('/Game/Models/Orion/Corridors/SM_OrionCeilingPipe_6m')
    crate,case,pump=[load('/Game/Models/Orion/Equipment/LowerDeckIndustrial/SM_Orion'+n) for n in ('CargoCrate','PartsCase','ServicePump')]
    gates=[]
    stores=[]
    assert all((flange,pipe,crate,case,pump))
    stations={
        'Drive overhaul':('RotorStand','FittingBench','DriveServiceUnit'),
        'Electrical service':('CableStation','PowerRegulator','FittingBench'),
        'Fabrication':('FittingBench','FabricationCabinet','RotorStand'),
        'Motor repair':('DriveServiceUnit','CableStation','FittingBench'),
    }
    shop={n:load('/Game/Models/Orion/Equipment/MachineShop/SM_Orion'+n)
          for row in stations.values() for n in row}
    assert all([steel,vent,trim,lens,cube,rack,*shop.values()])
    shops=[]
    previous=json.loads(plan.read_text()) if plan.exists() else {}
    def key(v):
        return tuple(round(c,1) for c in (v.x,v.y,v.z))
    old={tuple(p) for p in previous.get('fixture_cm',[])}
    lights=[i for i in layout.get_editor_property('lights') if key(i.get_editor_property('position')) not in old]
    groups={}
    sections={}
    banks=[]
    points=set()
    def batch(x,y):
        frame=bisect_right(bounds,x*100)
        side=1 if y>0 else -1
        cell=(frame,side,-1)
        if cell not in sections:
            ref=next((r for r in refs if tuple(getattr(r.get_editor_property('cell'),k) for k in 'xyz')==cell),None)
            assert ref is not None,cell
            obj=ref.get_editor_property('asset')
            assert obj
            sections[cell]=obj
            groups[cell]=[]
        return groups[cell]

    def part(x,y,h,w,d,t,mat,solid=False,model=cube,yaw=0):
        ext=model.get_bounds().box_extent
        tr=u.Transform(rotation=u.Rotator(yaw=yaw),scale=V(w*50/ext.x,d*50/ext.y,t*50/ext.z))
        tr.translation=V(x*100,y*100,z+h*100)-origin-tr.transform_location(model.get_bounds().origin)
        item=u.OrionQuarterProp()
        item.set_editor_properties(dict(mesh=model,collision=solid,transform=tr,materials=[mat] if mat else []))
        props.append(item)

    def stillage(px,py,levels,yaw):
        # Two columns of stores on a steel skid, with end posts and a retaining rail.
        stores.append([px,py,levels,yaw])
        sideways=yaw%180!=0
        def piece(dx,dy,h,w,d,t,mat,solid=False,model=cube):
            part(px-dy if sideways else px+dx,py+dx if sideways else py+dy,
                 h,w,d,t,mat,solid,model,yaw)
        piece(0,0,.06,3.08,1.30,.12,trim,True)
        for sign in (-1,1):
            for layer in range(levels):
                piece(sign*.71,0,.12+.9625*(layer+.5),1.34,.954,.9625,None,True,crate)
            piece(sign*1.46,0,.12+levels*.49,.12,1.24,levels*.98,steel)
        piece(0,0,.17+levels*.98,3.08,1.30,.10,trim)
        for edge in (-1,1):
            piece(0,edge*.55,levels*.96-.08,2.84,.07,.09,steel)

    def lamp(x,y,along=True):
        position=V(x*100,y*100,z+296)
        if key(position) in points:return
        points.add(key(position))
        light=u.OrionLaunchLight()
        light.set_editor_properties(dict(position=position,intensity=9800,radius=1760))
        lights.append(light)
        w,d=(3.2,.46) if along else (.46,3.2)
        part(x,y,3.37,w+.15,d+.15,.22,trim)
        part(x,y,3.243,w,d,.04,lens)

    # The 24 m return walls and the axial propulsion reserve are left intact.
    # Cross aisles at the frame junction, EVA hatch and both ends of the banks.
    for side in (-1,1):
        for col,(a,b) in enumerate([(-817,-767),(-767,-704),(-704,-641),(-641,-584)]):
            for row,(c,d) in enumerate([(30,67),(67,103),(103,144)]):
                if col==3 and row==2:continue
                x=(a+b)/2
                y=side*(c+d)/2
                props=batch(x,y)
                # All transforms in this batch share the section origin.
                origin=V(-71100,side*6530,z)
                w=b-a-12
                depth=d-c-12
                banks.append([x-w/2,y-depth/2,x+w/2,y+depth/2])
                part(x,y,1.75,w,depth,3.5,steel,True)
                for s in (-1,1):
                    face=y+s*depth/2
                    part(x,face+s*.04,.16,w,.08,.32,trim)
                    part(x,face+s*.05,2.92,w,.10,.24,trim)
                    part(x+s*w/2+s*.04,y,1.1,.08,depth,.15,trim)
                    purpose=list(stations)[(2*col+row+int(s==side))%len(stations)]
                    shops.append(dict(type=purpose,center_m=[x,face],aisle_side=s))
                    for k in (-1,0,1):
                        at=x+k*w*.31
                        part(at,face+s*.08,2.32,3.6,.16,.74,vent)
                        part(at,face+s*.16,2.87,2.4,.06,.055,lens)
                        part(at-2.6,face+s*.11,1.75,.32,.22,3.5,trim)
                        # All six meshes use UE +Y toward the aisle (Blender -Y).
                        # Keep the authored dimensions and rotate around the actual footprint.
                        model=shop[stations[purpose][k+1]]
                        e=model.get_bounds().box_extent*.01
                        part(at,face+s*(.32+e.y),e.z,2*e.x,2*e.y,2*e.z,
                             None,True,model,0 if s>0 else 180)
                    # Low steel restraints for stores and a fixed pump opposite.
                    for sign in (-1,1):
                        px=x+sign*w*.115
                        py=face+s*1.10
                        cargo=sign==side
                        part(px,py,.05,2.2,1.42,.10,trim,True)
                        part(px,py,.58125 if cargo else .6965,1.34 if cargo else 1.92,
                             .954 if cargo else 1.1484,.9625 if cargo else 1.193,None,True,
                             crate if cargo else pump,0 if s>0 else 180)
                        if cargo and (row+col+int(s>0))%2:
                            part(px,py,1.35606,.8174,.58194,.58712,None,True,case)
                        for lip in (-1,1):
                            part(px+lip*1.055,py,.15,.09,1.42,.20,steel)
                    # Keep each machine accessible. Vary stacks by frame and shop.
                    for end in (-1,1):
                        stillage(x+end*w*.203,face+s*1.23,1+(col+row+int(end==s))%2,
                                 0 if s>0 else 180)
                    # Recessed stores on the ends of the banks, beyond the service racks.
                    for dy in (-8.6,8.6):
                        stillage(x+s*(w/2+1.05),y+dy,1+(row+col+int(dy>0))%2,
                                 -90 if s>0 else 90)
                    # Brushed pipe modules above each machine row. End before hatch pockets.
                    count=round((w-6)/6)
                    span=(w-6)/count
                    for j in range(count):
                        part(x+(j-(count-1)/2)*span,face+s*2.1,3.29,span,2.9,.39,None,False,pipe)
                    for dy in (-5,0,5):
                        # Four steel foot plates. Each flange has a 24 mm bearing face and four studs.
                        rx=x+s*(w/2+.9)
                        for dx in (-.44,.44):
                            for offset in (-.53,.53):
                                part(rx+dx,y+dy+offset,.02125,.42,.57,.0425,None,False,flange)
                        part(rx,y+dy,1.074,1.04,1.24,2.1,None,True,rack,180 if s>0 else 0)
                # One shared bulkhead per internal aisle, 6 m clear when open.
                if row:
                    gx,gy=b-7.5,side*c
                    gates.append([gx,gy])
                    for direction in (-1,1):
                        part(gx,gy+direction*4.975,1.75,.36,2.05,3.5,steel,True)
                        part(gx,gy+direction*4.975,1.05,.39,2.05,.18,trim)
                        part(gx,gy+direction*4.23,2.05,.4,.08,1.6,lens)
                    part(gx,gy,3.39,.38,7.90,.22,trim)
                for edge in (c,d):
                    for j in range(5):lamp(a+(b-a)*j/5,side*edge)
                    lamp(b,side*edge)
                for edge in (a,b):
                    for j in (1,2):lamp(edge,side*(c+(d-c)*j/3),False)
        # Lighting along the inner engineering passage, away from the lift axis.
        props=batch(-790,side*15)
        for x in range(-928,-739,14):
            for y in (13,26):lamp(x,side*y)
        if side>0:
            for x in range(-921,-761,14):lamp(x,0)

    names=[]
    for (frame,side,level),obj in sections.items():
        origin=V(-71100,side*6530,z)
        rooms=[r for r in obj.get_editor_property('rooms') if (r.get_editor_property('transform').translation-origin).length()>.01]
        p=u.OrionQuartersPlacement()
        p.set_editor_properties(dict(room_class=u.OrionOfficerQuarters,transform=u.Transform(location=origin),furnishings=groups[frame,side,level]))
        rooms.append(p)
        obj.set_editor_property('rooms',rooms)
        names.append(obj.get_name())
    assert len(banks)==22 and len(gates)==14
    for obj in sections.values():assert assets.save_loaded_asset(obj,False)
    layout.set_editor_property('lights',lights)
    assert assets.save_loaded_asset(layout,False)
    plan.write_text(json.dumps(dict(deck=11,frame=10,area='Aft machine shops and engineering galleries',shops=shops,stillage_centers_m_levels_yaw=stores,bulkheads_m=gates,sealed_bounds_m=banks,sections=names,fixture_cm=sorted(points)),indent=2)+'\n')
    u.log('AftFit '+str((names,len(points),sum(map(len,groups.values())))))

bake()
import gc
gc.collect()
