"""Keep the oversize D11 common-mess grid out of the fitted O-Club and opposite galley."""
import unreal as u
from collections import Counter
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
section=assets.load_asset('/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_P3_N1_N1')
rooms=list(section.get_editor_property('rooms'))
removed=Counter()
for p in rooms:
    t=p.get_editor_property('transform')
    if 'CommonMess' not in p.get_editor_property('room_class').get_name() or abs(t.translation.x+43069.51)>1:continue
    items=list(p.get_editor_property('furnishings')) or list(u.get_default_object(p.get_editor_property('room_class')).get_editor_property('furnishings'))
    kept=[]
    for f in items:
        mesh=f.get_editor_property('mesh')
        v=t.transform_location(f.get_editor_property('transform').transform_location(mesh.get_bounds().origin))
        if -45500<v.x<-42400 and -1790<v.y<-400 and mesh.get_name() in ('SM_OrionDiningTable','SM_OrionDiningChair','SM_OrionWatchMug'):
            removed[mesh.get_name()]+=1
        else:kept.append(f)
    assert kept
    p.set_editor_property('furnishings',kept)
u.log('ClubClearance '+str(removed))
if removed:
    assert removed['SM_OrionDiningTable']==7 and removed['SM_OrionDiningChair']==43
    section.set_editor_property('rooms',rooms)
    assert assets.save_loaded_asset(section,False)
    u.log('ClubClearance saved')
