"""Furnish surveyed command areas without changing the main bridge control stations."""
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
assert all(models.values()),models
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
    m=models[k]
    b=m.get_bounds()
    e=b.box_extent
    tr=u.Transform(rotation=u.Rotator(yaw=yaw),scale=V(w/(2*e.x),d/(2*e.y),h/(2*e.z)))
    tr.translation=V(x,y,z+h/2)-tr.transform_location(b.origin)
    prop=u.OrionQuarterProp()
    prop.set_editor_properties(dict(mesh=m,transform=tr,collision=h>=30))
    items.append(prop)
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
            fit('monitor',dx,25*side,84,78,30,56,90*side-90)
            fit('tablet',dx,-23*side,84,32,23,4,90*side-90)
    elif kind=='brief':
        fit('table',0,0,0,460,126,80)
        for dx in (-162,0,162):
            fit('foot',dx,0,0,42,57,4)
            for s in (-1,1):
                fit('seat',dx,117*s,0,62,62,100,-90*s)
                fit('tablet',dx,39*s,80,32,23,4,180 if s<0 else 0)
    elif kind=='observe':
        for dx in (-248,0,248):
            fit('bench',dx,0,0,80,204,96,90*side)
    elif kind=='relay':
        for dx in (-282,-140,140,282):
            fit('rack',dx,0,0,104,124,210,90*side)
        fit('display',0,0,0,92,31,185,90*side)
    p=u.OrionQuartersPlacement()
    p.set_editor_properties(dict(room_class=u.OrionOfficerQuarters,transform=u.Transform(location=pt),furnishings=items))
    rooms.append(p)
    section_data['section']=obj.get_name()
    section_data['props']=len(items)
    bulb=u.OrionLaunchLight()
    at=pt+V(0,0,350)
    bulb.set_editor_properties(dict(position=at,intensity=1660,radius=905))
    lights[:]=[b for b in lights if (b.get_editor_property('position')-at).length()>.1]
    lights.append(bulb)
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
