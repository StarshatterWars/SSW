"""Deck 14 shop islands and parking services, outside the transport and lift envelopes."""
from bisect import bisect_right
from pathlib import Path
import unreal as u,json,collections
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
refs=list(layout.get_editor_property('interior_sections'))
cells={tuple(getattr(r.get_editor_property('cell'),k) for k in 'xyz') for r in refs}
bounds=next(list(s.get_editor_property('frame_boundaries')) for s in layout.get_editor_property('interior_frame_slices') if s.get_editor_property('height_index')==-14)
folder='/Game/Models/Orion/LaunchBay/InteriorSections'
base='/Game/Models/Orion/RoomEquipment/SM_Orion'
industrial='/Game/Models/Orion/Equipment/LowerDeckIndustrial/SM_Orion'
paths=dict(pump=industrial+'ServicePump',crate=industrial+'CargoCrate',case=industrial+'PartsCase',
           rack=base+'ServiceRack',desk=base+'FlightMaintenanceBench',console=base+'StraightConsole',
           pod='/Game/Models/CargoPod/SM_CargoPod',bot='/Game/Models/MaintenanceBot/SM_MaintenanceBot')
models={k:assets.load_asset(v) for k,v in paths.items()}
assert all(models.values())
groups={}
lamps=[]
report=[]
def add(kind,dx,y,z=0,yaw=0):
    mesh=models[kind]
    b=mesh.get_bounds()
    tr=u.Transform(rotation=u.Rotator(yaw=yaw))
    mid=u.Vector(dx*100,side*(y-59)*100,z*100+b.box_extent.z)
    tr.translation=mid-tr.transform_location(b.origin)
    p=u.OrionQuarterProp()
    p.set_editor_properties(dict(mesh=mesh,transform=tr,collision=True))
    items.append(p)
def lamp(dx,y):
    light=u.OrionLaunchLight()
    light.set_editor_properties(dict(position=u.Vector((cx+dx)*100,side*y*100,-4930),intensity=5100,radius=2250))
    lamps.append(light)
def section(key):
    if key in groups:return groups[key]
    name='DA_OrionRooms_'+'_'.join(('N' if n<0 else 'P')+str(abs(n)) for n in key)
    path=folder+'/'+name
    if key in cells:
        obj=assets.load_asset(path)
    else:
        factory=u.DataAssetFactory()
        factory.set_editor_property('data_asset_class',u.OrionRoomSection)
        obj=assets.load_asset(path) if assets.does_asset_exist(path) else u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder,u.OrionRoomSection,factory)
        ref=u.OrionRoomSectionReference()
        ref.set_editor_properties(dict(cell=u.IntVector(*key),asset=obj))
        refs.append(ref)
    groups[key]=(obj,list(obj.get_editor_property('rooms')))
    return groups[key]
for kind,centers in [('parking',[-80,-24,32,88]),('maintenance',[156,187.5,287.5,320]),('machine',[371,404,504,538])]:
 for side in (-1,1):
    for cx in centers:
        obj,rooms=section((bisect_right(bounds,cx*100),side,-14))
        origin=u.Vector(cx*100,5900*side,-5500.8)
        rooms[:]=[p for p in rooms if (p.get_editor_property('transform').translation-origin).length()>.1]
        items=[]
        if kind=='parking':
            # The outline at +/-20 m is reserved for the parked fighter.
            for y,objtype in [(44,'rack'),(50,'pump'),(56,'bot'),(64,'crate'),(70,'desk'),(76,'console')]:
                add(objtype,23.5,y,0,0)
            lamp(23.5,60)
        else:
            raised=cx in (187.5,287.5,404,504)
            for dx in (-9,9):
                for j,y in enumerate((39,46,54,65,73,79)):
                    add(('rack','desk','pump','rack','console','crate')[j],dx,y,0,0 if dx>0 else 180)
                lamp(dx,49)
                lamp(dx,73)
            add('pod' if kind=='maintenance' else 'pump',0,76.9,1.008 if raised else 0)
            add('bot',0,69)
            for dx in (-4,0,4):
                add('crate',dx,41)
                add('case',dx,46)
            if kind=='machine':
                for dx in (-3,3):
                    add('desk',dx,55)
                    add('rack',dx,61)
        room=u.OrionQuartersPlacement()
        room.set_editor_properties(dict(room_class=u.OrionOfficerQuarters,transform=u.Transform(location=origin),furnishings=items))
        rooms.append(room)
        report.append([kind,cx,side*59,len(items),obj.get_name()])
for obj,rooms in groups.values():
    obj.set_editor_property('rooms',rooms)
    assert assets.save_loaded_asset(obj,False)
    u.log('ShopSaved '+obj.get_path_name())
existing=[l for l in layout.get_editor_property('lights') if not (l.get_editor_property('intensity')==5100 and any((l.get_editor_property('position')-a.get_editor_property('position')).length()<.1 for a in lamps))]
layout.set_editor_property('interior_sections',refs)
layout.set_editor_property('lights',existing+lamps)
assert assets.save_loaded_asset(layout,False)
(Path(u.Paths.project_dir())/'Saved/ShopInventory.json').write_text(json.dumps(report))
u.log('ShopReady '+str((len(report),sum(row[3] for row in report))))
