"""Face each mess chair toward its own table without translating its footprint."""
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


from math import atan2,hypot,degrees
verified=adjusted=meals=0
counts={}
updates=[]
for obj,key,group in sections:
    dirty=False
    for p in group:
        tr=p.get_editor_property('transform')
        if tr.translation.z>5200:continue
        props=list(p.get_editor_property('furnishings'))
        sizes={}
        tables=[]
        chairs=[]
        for f in props:
            mesh=f.get_editor_property('mesh')
            if not mesh:continue
            name=mesh.get_name()
            t=f.get_editor_property('transform')
            c=t.transform_location(mesh.get_bounds().origin)
            if name in ('SM_OrionMessTable','SM_OrionDiningTable','SM_OrionDiningTableCompact','SM_OfficeDesk_V2'):
                tables.append((c,name))
                if name=='SM_OrionMessTable':
                    e=mesh.get_bounds().box_extent
                    v=t.rotation.rotate_vector(u.Vector(e.x*t.scale3d.x,e.y*t.scale3d.y,0))
                    sizes[(c.x,c.y)]=(abs(v.x),abs(v.y))
            if name=='SM_Chair_Dinning':chairs.append((c,mesh,t,f))
        pairs={}
        edited=False
        for c,mesh,t,f in chairs:
            candidates=[(hypot(a.x-c.x,a.y-c.y),a,name) for a,name in tables if abs(a.z-c.z)<50]
            if not candidates:continue
            dist,a,name=min(candidates,key=lambda r:r[0])
            if not 35<=dist<=150:continue
            dx,dy=a.x-c.x,a.y-c.y
            if name=='SM_OrionMessTable':
                w,h=sizes[(a.x,a.y)]
                if abs(w-79)<1 and abs(h-41)<1:
                    assert abs(abs(dx)-42)<1 and abs(abs(dy)-86)<1,(dx,dy)
                    pairs.setdefault((a.x,a.y),set()).add((dx>0,dy>0))
                    dx=0
                    dist=abs(dy)
                else:
                    k=(round(w),round(h),round(abs(dx)),round(abs(dy)))
                    counts[k]=counts.get(k,0)+1
                    assert abs(dx)<w and abs(dy)>h
                    dx=0
                    dist=abs(dy)
            def dot(transform):
                facing=transform.rotation.rotate_vector(u.Vector(-1,0,0))
                return (dx*facing.x+dy*facing.y)/dist
            if dot(t)<.999:
                t.rotation=u.Rotator(yaw=degrees(atan2(-dy,-dx))).quaternion()
                t.translation+=c-t.transform_location(mesh.get_bounds().origin)
                f.set_editor_property('transform',t)
                edited=True
                adjusted+=1
            assert dot(t)>.999 and (t.transform_location(mesh.get_bounds().origin)-c).length()<.01
            verified+=1
            if name=='SM_OrionMessTable':meals+=1
        assert all(len(pair)==4 for pair in pairs.values())
        if pairs:u.log('LongTables '+str(len(pairs)))
        if edited:
            p.set_editor_property('furnishings',props)
            dirty=True
    if dirty:updates.append((obj,key,group))
u.log('ExtraSeats '+str(counts))
u.log(f'SeatAudit {verified} verified {adjusted} adjusted {meals} dining {len(updates)} sections')
assert meals>=392
for obj,key,group in updates:
    obj.set_editor_property(key,group)
    assert assets.save_loaded_asset(obj,False)
    u.log('SeatSaved '+obj.get_path_name())
