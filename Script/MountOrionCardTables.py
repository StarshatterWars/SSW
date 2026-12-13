"""Bolt the imported Orion card tables to the deck after fitting the recreation rooms."""
import unreal as u
from collections import Counter
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
foot=assets.load_asset('/Game/Models/Orion/CommonRooms/SM_OrionTableMount')
post=assets.load_asset('/Engine/BasicShapes/Cylinder')
steel=assets.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')
assert foot and post and steel
pending=[]
counts=Counter()
for deck,layer,z in [(8,7,2825),(9,4,1830)]:
 for side in ('N1','P1'):
    obj=assets.load_asset(f'/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_P9_{side}_P{layer}')
    rooms=list(obj.get_editor_property('rooms'))
    n=0
    for room in rooms:
        t=room.get_editor_property('transform')
        props=list(room.get_editor_property('furnishings'))
        tables=[p for p in props if p.get_editor_property('mesh').get_name() in ('SM_GameTable','SM_Poker_Table')]
        if not tables:continue
        for table in tables:
            m=table.get_editor_property('mesh')
            center=t.transform_location(table.get_editor_property('transform').transform_location(m.get_bounds().origin))
            assert 37<center.z-z<42,center
            def mount(mesh,w,d,h,base):
                b=mesh.get_bounds()
                ex=b.box_extent
                tr=u.Transform(scale=u.Vector(w/(2*ex.x),d/(2*ex.y),h/(2*ex.z)))
                target=u.Vector(center.x,center.y,z+base+h/2)
                tr.translation=t.inverse_transform_location(target)-tr.transform_location(b.origin)
                assert (t.transform_location(tr.transform_location(b.origin))-target).length()<.1
                props[:]=[a for a in props if not (a.get_editor_property('mesh')==mesh and (a.get_editor_property('transform').translation-tr.translation).length()<.1)]
                f=u.OrionQuarterProp()
                f.set_editor_properties(dict(mesh=mesh,transform=tr,materials=[steel]*len(mesh.get_editor_property('static_materials')),collision=False))
                props.append(f)
            mount(foot,82,82,5,0)
            mount(post,54,54,59,4)
            mount(post,76,76,6,62)
            n+=1
            counts[m.get_name()]+=1
            u.log('CardMountSlots '+str([s.material_slot_name for s in m.get_editor_property('static_materials')]))
        room.set_editor_property('furnishings',props)
    assert n==8,n
    pending.append((obj,rooms))
for obj,rooms in pending:
    obj.set_editor_property('rooms',rooms)
    assert assets.save_loaded_asset(obj,False)
u.log('CardMounts '+str(counts))
