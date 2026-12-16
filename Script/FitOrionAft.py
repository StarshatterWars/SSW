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
    assert flange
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

    def lamp(x,y,along=True):
        position=V(x*100,y*100,z+296)
        if key(position) in points:return
        points.add(key(position))
        light=u.OrionLaunchLight()
        light.set_editor_properties(dict(position=position,intensity=4200,radius=1490))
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
                    for dy in (-5,0,5):
                        # Four steel foot plates. Each flange has a 24 mm bearing face and four studs.
                        rx=x+s*(w/2+.9)
                        for dx in (-.44,.44):
                            for offset in (-.53,.53):
                                part(rx+dx,y+dy+offset,.02125,.42,.57,.0425,None,False,flange)
                        part(rx,y+dy,1.074,1.04,1.24,2.1,None,True,rack,180 if s>0 else 0)
                for edge in (c,d):
                    for j in range(4):lamp(a+(b-a)*j/4,side*edge)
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
    assert len(banks)==22
    for obj in sections.values():assert assets.save_loaded_asset(obj,False)
    layout.set_editor_property('lights',lights)
    assert assets.save_loaded_asset(layout,False)
    plan.write_text(json.dumps(dict(deck=11,frame=10,area='Aft machine shops and engineering galleries',shops=shops,sealed_bounds_m=banks,sections=names,fixture_cm=sorted(points)),indent=2)+'\n')
    u.log('AftFit '+str((names,len(points),sum(map(len,groups.values())))))

bake()
import gc
gc.collect()
