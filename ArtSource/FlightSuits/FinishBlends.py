import bpy as b
from pathlib import Path
from mathutils import Matrix
r=Path.cwd()/'ArtSource/FlightSuits/Rig'
for size in ['Pilot','Zuri']:
    path=r/(size+'_Rig.blend')
    b.ops.wm.open_mainfile(filepath=str(path))
    b.context.preferences.filepaths.save_version=0
    rig=b.data.objects['root']
    rig.matrix_world=Matrix.Identity(4)
    b.context.view_layer.update()
    for m in list(b.context.scene.objects):
        if m.type!='MESH':continue
        assert max(m.dimensions)<200
        key=m.name[4:]
        if key.endswith('_Duty'):key='Alliance_'+size+'_DutyBlue'
        elif not key.endswith('_Flight'):key='Gear'+key.split('_')[-1]
        mat=m.data.materials[0]
        mat.use_nodes=True
        nt=mat.node_tree
        node=nt.nodes.get("Image Texture") or nt.nodes.new('ShaderNodeTexImage')
        node.image=b.data.images.load(str(r.parent/'PBR'/(key+'.png')))
        node.image.pack()
        nt.links.new(node.outputs[0],nt.nodes['Principled BSDF'].inputs['Base Color'])
    b.data.orphans_purge(do_recursive=True)
    b.ops.wm.save_as_mainfile(filepath=str(path),compress=True)
    print('DATA',size,rig.scale[:])
