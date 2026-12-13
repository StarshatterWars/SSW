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
    assert abs(x)+dx/2 <= 400 and 0 <= y-dy/2 and y+dy/2 <= 1000, (path,x,y)
    assert abs(x)-dx/2 >= 130, (path,'intrudes on the 2.6 m aisle')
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
plans={
 'Deck crew support':['desk','chair','locker','locker','seat','seat'],
 'Launch support shop':['console'],
 'Equipment store':['console'],
 'Maintenance':['locker'],
 'Engineering crew services':['locker','locker','seat','seat'],
 'Freight office':['console','rack'],
 'Cargo inspection':['console'],
 'Engineering spares':['bench']
}
def box(prop):
    b=prop.get_editor_property('mesh').get_bounding_box()
    t=prop.get_editor_property('transform')
    pts=[t.transform_location(u.Vector(x,y,z)) for x in (b.min.x,b.max.x) for y in (b.min.y,b.max.y) for z in (b.min.z,b.max.z)]
    return (min(p.x for p in pts),min(p.y for p in pts),max(p.x for p in pts),max(p.y for p in pts))

def free(rect,occupied):
    x,y,a,b=rect
    return all(x>=k+16 or a<=i-16 or y>=l+16 or b<=j-16 for i,j,k,l in occupied)

inventory={}
changes=[]
checked=set()
for deck in floors:
 for room in data[deck]['rooms']:
    x,y=room['door']
    matches=[(obj,key,group,p) for obj,key,group in sections for p in group
             if (p.get_editor_property('transform').translation-u.Vector(x*100,y*100,floors[deck])).length()<2]
    assert len(matches)==1,(room['code'],len(matches))
    checked.add(room['code'])
    obj,key,group,p=matches[0]
    items=list(p.get_editor_property('furnishings'))
    original=len(items)
    occupied=[box(f) for f in items]
    for index,kind in enumerate(plans.get(room['name'],[])):
        path,w,d,h=options[kind]
        mesh=u.load_asset(path)
        if sum(f.get_editor_property('mesh')==mesh for f in items)>plans[room['name']][:index].count(kind):
            continue
        slots=[(sign*306,mid,-90*sign) for mid in (790,572,360,151) for sign in (1,-1)]
        if kind=='desk': slots=[(-260,490,180)]
        if kind=='chair': slots=[(-260,396,-90)]
        for px,py,yaw in slots:
            f=fitted_prop(path,px,py,0,w,d,h,yaw)
            b=box(f)
            if free(b,occupied):
                occupied.append(b)
                items.append(f)
                u.log(f"LowerFit {room['code']} {kind} {px} {py}")
                break
    if len(items)>original:
        p.set_editor_property('furnishings',items)
        changes.append((obj,key,group))
    assert len(items)>=4,room['code']
    inventory[room['code']]=dict(section=obj.get_path_name(),room_class=p.get_editor_property('room_class').get_path_name(),
        origin_cm=[x*100,y*100,round(floors[deck],3)],
        contents=[f.get_editor_property('mesh').get_path_name() for f in items])
assert len(checked)==32
saved=set()
for obj,key,group in changes:
    if obj.get_path_name() not in saved:
        obj.set_editor_property(key,group)
        assert assets.save_loaded_asset(obj,False)
        saved.add(obj.get_path_name())
u.log(f"LowerChecked rooms={len(checked)} updated={len(changes)} assets={len(saved)}")

# Snapshot both streamed and fixed placements for the ArtSource room index.
(root/'Saved/OrionLowerRooms.json').write_text(json.dumps(inventory,indent=2))
