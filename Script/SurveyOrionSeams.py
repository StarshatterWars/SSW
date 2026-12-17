"""Read final launch layout geometry, including floor transforms and the current outer shell."""
import unreal as u,json,re
from pathlib import Path
root=Path(u.Paths.project_dir())
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
get=lambda a,k:a.get_editor_property(k)
data={}
for g in get(layout,'mesh_groups'):
    m=get(g,'mesh')
    if not m:continue
    n=m.get_name()
    if n=='SM_OrionDeck11Welded':n='Orion_D11_Floor_Welded'
    if n!='OrionHullCommandWindows' and not re.match(r'Orion_D[01]\d_.*Floor',n):continue
    for t in get(g,'transforms'):
        tris=data.setdefault(n,[])
        for i in range(m.get_num_sections(0)):
            verts,idx,*_=u.ProceduralMeshLibrary.get_section_from_static_mesh(m,0,i)
            v=[tuple(round(x,3) for x in t.transform_location(a).to_tuple()) for a in verts]
            for j in range(0,len(idx),3):tris.append([v[k] for k in idx[j:j+3]])
        u.log('SEAM '+str((n,len(tris),t.translation.to_tuple(),get(g,'walk_collision'))))
assert 'OrionHullCommandWindows' in data
(root/'Saved/Automation/OrionShellTriangles.json').write_text(json.dumps(data))
