"""Fit both D09 crew lounge shells as mirrored screening rooms."""
from pathlib import Path
import unreal as u,collections,json
root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
folder='/Game/ThirdPerson/OrionRecreation/'
frame=folder+'SM_OrionCinemaFrame'
cube='/Engine/BasicShapes/Cube'
navy=assets.load_asset('/Game/Models/Orion/CommonRooms/M_OrionVendingNavy')
steel=assets.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')
cyan=assets.load_asset('/Game/Models/Orion/CommonRooms/M_OrionVendingStatusCyan')
if not assets.does_asset_exist(frame):
    mesh=assets.duplicate_asset(cube,frame)
    mesh.set_material(0,navy)
    assert assets.save_loaded_asset(mesh,False)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
signs=list(layout.get_editor_property('interior_signs'))
report=root/'Saved/RecInventory.json'
rows=json.loads(report.read_text())
def add(path,x,y,z,w,d,h,mat=None,yaw=0):
    m=assets.load_asset(path)
    b=m.get_bounds()
    e=b.box_extent
    t=u.Transform(rotation=u.Rotator(yaw=yaw),scale=u.Vector(w/(2*e.x),d/(2*e.y),h/(2*e.z)))
    t.translation=u.Vector(x,y*side,z+h/2)-t.transform_location(b.origin)
    prop=u.OrionQuarterProp()
    prop.set_editor_properties(dict(mesh=m,transform=t,collision=h>35))
    if mat:prop.set_editor_property('materials',[mat]*len(m.get_editor_property('static_materials')))
    items.append(prop)
for side,letter in [(-1,'P'),(1,'S')]:
    sec=assets.load_asset('/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_P9_'+('P1' if side>0 else 'N1')+'_P4')
    rooms=list(sec.get_editor_property('rooms'))
    origin=u.Vector(48000,18700*side,1830)
    room=next(p for p in rooms if (p.get_editor_property('transform').translation-origin).length()<1)
    items=[p for p in room.get_editor_property('furnishings') if p.get_editor_property('mesh').get_name() in ('SM_OrionMWRHandbook','SM_OrionBriefingWallPanel')]
    assert len(items)==2
    add(frame,1500,0,69,24,816,472,navy)
    for y in (-414,414):add(cube,1496,y,69,22,5,472,steel)
    add(cube,1486,0,64,7,820,4,cyan)
    for row in range(4):
        x=554-row*134
        for y in (-329,-226,-123,123,226,329):
            add(folder+'SM_Chair',x,y,0,74,73,110,None,-90)
            add('/Game/Models/Orion/CommonRooms/SM_OrionTableMount',x,y,0,53,53,4,steel)
    for y in (-404,404):
        add(cube,350,y,0,536,6,3,cyan)
    for y in (-435,435):
        add(cube,-941,y,0,42,625,385,navy)
        add(cube,-917,y,76,6,605,4,cyan)
        for j in (-1,1):
            add('/Game/Models/Orion/RoomEquipment/SM_OrionTransitBench',-820,y+j*144,0,84,215,105,None,0)
    for j,name in enumerate(('Falcon','Thunderbolt','Courageous','Devastator')):
        y=(-586,-210,210,586)[j]
        mat=assets.load_asset('/Game/ThirdPerson/OrionFleetPortraits/M_FleetPortrait_'+name)
        assert mat
        add(cube,-1576,y,82,10,325,212,navy)
        add(cube,-1568,y,92,3,305,192,mat)
    for y in (-598,598):
        for x in (-500,350,1200):
            add(cube,x,y,558,562,23,10,navy)
            add(cube,x,y,553,544,12,5,cyan)
    for sign in signs:
        if (sign.get_editor_property('transform').translation-(origin+u.Vector(0,-side*818,306))).length()<1:
            sign.set_editor_property('text','ALLIANCE MWR   /   CINEMA   /   '+('PORT' if side<0 else 'STARBOARD'))
    room.set_editor_property('furnishings',items)
    sec.set_editor_property('rooms',rooms)
    assert assets.save_loaded_asset(sec,False)
    code='D09-REC-'+letter+'1'
    row=next(r for r in rows if r['actor']==code)
    counts=collections.Counter(p.get_editor_property('mesh').get_path_name() for p in items)
    row.update(label=code+' MWR Cinema',contents=[dict(asset=k,count=v) for k,v in sorted(counts.items())])
    u.log('CinemaFit '+str((code,len(items))))
layout.set_editor_property('interior_signs',signs)
assert assets.save_loaded_asset(layout,False)
report.write_text(json.dumps(rows))
