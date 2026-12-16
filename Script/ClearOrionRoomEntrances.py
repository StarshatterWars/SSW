"""Clear overlapping wall runs and lamp housings from Orion room entrances."""
import unreal as u
from pathlib import Path
import json

root=Path(u.Paths.project_dir())
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
plans=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
rooms=json.loads((plans/'OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
groups=list(layout.get_editor_property('mesh_groups'))
portals=[]
for deck,info in rooms.items():
    for r in info['rooms']:
        if r.get('bounds') and int(deck) in (5,6,7,8,9,10,12,13,14) and r['name']!='EVA airlock':
            x,y=r['door']
            portals.append((x*100,y*100,info['floor_z_cm'],r['code']))
hits={}
for g in groups:
    mesh=g.get_editor_property('mesh')
    if not mesh:
        continue
    name=mesh.get_name()
    if name not in ('SM_OrionCorridorWall_RecessedStripe','Cube','SM_OrionTechnicalWallLight'):
        continue
    bb=mesh.get_bounds()
    items=[]
    changed=False
    for t in g.get_editor_property('transforms'):
        center=t.transform_location(bb.origin)
        x,y,z=center.to_tuple()
        e=bb.box_extent
        sx,sy,sz=t.scale3d.to_tuple()
        w,h=abs(e.x*sx),abs(e.y*sy)
        if round(t.rotation.rotator().yaw/90)%2:
            w,h=h,w
        is_lamp=name=='SM_OrionTechnicalWallLight'
        band=name=='Cube' and abs(sz-.08)<.001 and h<2
        if not is_lamp and not band and (w<25 or h>12 or abs(e.z*sz)<125):
            items.append(t)
            continue
        spans=[(x-w,x+w)]
        for X,Y,Z,code in portals:
            if abs(x-X)>w+120 or abs(y-Y)>24:
                continue
            if is_lamp and abs(x-X)<w+114 and abs(z-Z-245)<40:
                spans=[]
            elif code in ('D12-P-07','D12-S-08','D12-P-09','D12-S-10','D14-P-13','D14-S-16','D14-P-14','D14-S-15') and abs(z-Z-140)<65 and (band or w<=1100) and x+w>X-86.9 and x-w<X+86.9:
                # These retrofitted rooms have their own complete jambs and lintel.
                if band:
                    spans=[(l,r) for a,b in spans for l,r in ((a,min(b,X-87)),(max(a,X+87),b)) if r-l>1]
                else:
                    spans=[]
            else:
                continue
            hits.setdefault(code,[]).append(name)
            changed=True
        if spans==[(x-w,x+w)]:
            items.append(t)
        elif spans:
            assert band
            for a,b in spans:
                items.append(u.Transform(location=u.Vector((a+b)/2,y,z),scale=u.Vector((b-a)/100,h/50,.08)))
    if changed:
        g.set_editor_property('transforms',items)
u.log('PORTAL_FIX '+str(hits)[:1600])
if hits:
    assert '-VerifyDoors' not in u.SystemLibrary.get_command_line()
    layout.set_editor_property('mesh_groups',groups)
    assert u.get_editor_subsystem(u.EditorAssetSubsystem).save_loaded_asset(layout,False)
