import bpy as b, numpy as np
from pathlib import Path
r=Path.cwd()/'ArtSource/FlightSuits/Rig'
for size in ['Pilot','Zuri']:
 b.ops.wm.open_mainfile(filepath=str(r/(size+'_Rig.blend')))
 for k in ['Boots','DutyBoots','Gloves','Duty','Flight']:
    obj=b.data.objects['SKM_'+('Alliance_' if k=='Flight' else '')+size+'_'+k]
    m=obj.data
    m.calc_loop_triangles()
    ids=np.array([x.loops[:] for x in m.loop_triangles])
    uv=np.array([i.uv[:] for i in m.uv_layers.active.data])[ids]
    pos=np.array([v.co[:] for v in m.vertices])[np.array([x.vertices[:] for x in m.loop_triangles])]
    print('DATA',size,k,uv.min((0,1)),uv.max((0,1)),len(uv))
    if k in ['Boots','DutyBoots','Gloves']:np.savez(Path.cwd()/'Saved/OrionQA'/(size+k+'.npz'),pos=pos,uv=uv)
