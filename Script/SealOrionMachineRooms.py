"""Install sealed, non-enterable equipment volumes in surveyed spare room ends."""
from pathlib import Path
import unreal as u
import json
root=Path(u.Paths.project_dir())
base=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
plan=json.loads((base/'OrionMachineRooms.json').read_text())
index=json.loads((base/'OrionRoomIndex.json').read_text())['decks']
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
cube=assets.load_asset('/Engine/BasicShapes/Cube')
steel=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
vent=assets.load_asset('/Game/Models/Orion/LaunchBay/Briefing/M_BriefingWallVent')
trim=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
assert all([cube,steel,vent,trim])
groups={}
for zone in plan:
    section=zone['section']
    if section not in groups:
        obj=assets.load_asset('/Game/Models/Orion/LaunchBay/'+('' if section=='DA_OrionLaunchBay' else 'InteriorSections/')+section)
        groups[section]=obj,list(obj.get_editor_property('officer_quarters' if section=='DA_OrionLaunchBay' else 'rooms'))
    obj,rooms=groups[section]
    v=index[str(zone['deck'])]
    r=next(r for r in v['rooms'] if r['code']==zone['room'])
    actor=next(a for a in v['authored_room_actors'] if a['actor']==r['authored_room_actors'][0])
    origin=u.Vector(*actor['origin_cm'])
    matches=[p for p in rooms if (p.get_editor_property('transform').translation-origin).length()<5]
    assert len(matches)==1,zone
    p=matches[0]
    t=p.get_editor_property('transform')
    assert (t.scale3d-u.Vector(1,1,1)).length()<.001,t
    props=list(p.get_editor_property('furnishings')) or list(u.get_default_object(p.get_editor_property('room_class')).get_editor_property('furnishings'))
    assert props
    a,b,c,d=zone['bounds_m']
    s=zone['side']
    face=a if s>0 else c
    y=(b+d)/2
    z=zone['floor_m']
    def part(x1,y1,h,w,depth,height,mat,solid=False):
        loc=t.inverse_transform_location(u.Vector(x1*100,y1*100,(z+h)*100))
        tr=u.Transform(location=loc,rotation=u.Rotator(yaw=-t.rotation.rotator().yaw),scale=u.Vector(w,depth,height))
        assert (t.transform_location(loc)-u.Vector(x1*100,y1*100,(z+h)*100)).length()<.2
        props[:]=[f for f in props if not (f.get_editor_property('mesh')==cube and (f.get_editor_property('transform').translation-loc).length()<.1)]
        piece=u.OrionQuarterProp()
        piece.set_editor_properties(dict(mesh=cube,transform=tr,materials=[mat],collision=solid))
        props.append(piece)
    # Use a solid blocker for the entire void. No interior mesh, light or actor.
    part((a+c)/2-.025*s,y,1.67,c-a-.05,d-b-.1,3.34,steel,True)
    part(face-.018*s,y,.12,.044,d-b-.18,.24,trim)
    for offset in (-2.6,2.6):
        part(face-.024*s,y+offset,2.33,.055,2.2,.9,trim)
        part(face-.060*s,y+offset,2.33,.03,2.06,.76,vent)
    p.set_editor_property('furnishings',props)
for obj,rooms in groups.values():
    obj.set_editor_property('officer_quarters' if obj.get_name()=='DA_OrionLaunchBay' else 'rooms',rooms)
    assert assets.save_loaded_asset(obj,False),obj
u.log('MachineVolumes saved '+str((len(plan),len(groups))))
