"""Supply shallow invisible collision only beneath surveyed room and passage floors."""
import json, unreal as u
from pathlib import Path
root=Path(u.Paths.project_dir())
src=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
d=json.loads((src/'OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
pack=json.loads((src/'OrionDeckPackPlacement.json').read_text())
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
cube=u.load_asset('/Engine/BasicShapes/Cube')
supports=[]
for deck in ('11','12','13','14'):
    rectangles=[r['bounds'] for r in d[deck]['rooms'] if 'bounds' in r]
    if deck!='11':
        for route in pack[deck]['routes']:
            xs,ys=zip(*route['outline'])
            rectangles.append([min(xs),min(ys),max(xs),max(ys)])
    for a,b,c,e in rectangles:
        assert 0<c-a<160 and 0<e-b<16
        supports.append(u.Transform(location=u.Vector(50*(a+c),50*(b+e),d[deck]['floor_z_cm']-5.5),
            scale=u.Vector(c-a,e-b,.10)))
assert len(supports)==72
groups=list(layout.get_editor_property('mesh_groups'))
matches=[i for i,g in enumerate(groups) if g.get_editor_property('mesh')==cube and g.get_editor_property('hidden')
    and len(g.get_editor_property('transforms'))==len(supports)
    and all(abs(t.scale3d.z-.10)<.001 for t in g.get_editor_property('transforms'))]
assert len(matches)<=1
if not matches:
    group=u.OrionLaunchMeshGroup()
    group.set_editor_properties(dict(mesh=cube,walk_collision=True,hidden=True,chase_row=-1,transforms=supports))
    groups.append(group)
    layout.set_editor_property('mesh_groups',groups)
    assert u.get_editor_subsystem(u.EditorAssetSubsystem).save_loaded_asset(layout,False)
u.log('WalkSupportCount '+str(len(supports)))
