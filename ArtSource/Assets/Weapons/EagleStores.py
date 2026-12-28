"""Blender 4.1. Shorten the cylindrical middle of each carried store by
18 percent of overall length. Retain the original nose, tail, UVs and materials.
The aft datum stays fixed so the existing thruster detail can share its transform.
"""
import bpy
from pathlib import Path
from mathutils import Matrix
root=Path(__file__).resolve().parent
out=root/'Eagle'
out.mkdir(exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
for label in ('Javelin','Hammer','Vector','Harpoon'):
    bpy.ops.object.select_all(action='DESELECT')
    bpy.ops.import_scene.fbx(filepath=str(root/label/(label.lower()+'.fbx')))
    parts=[o for o in bpy.context.selected_objects if o.type=='MESH']
    assert parts
    for o in parts:
        transform=o.matrix_world.copy()
        o.parent=None
        o.matrix_world=Matrix.Identity(4)
        o.data.transform(transform)
    points=[v for o in parts for v in o.data.vertices]
    start=min(v.co.y for v in points)
    end=max(v.co.y for v in points)
    length=end-start
    assert length>1
    for v in points:
        u=(v.co.y-start)/length
        v.co.y+=.18*length*max(0.,min(1.,(.68-u)/.40))
    after=end-min(v.co.y for v in points)
    assert abs(after/length-.82)<1.e-5
    bpy.ops.object.select_all(action='DESELECT')
    for o in parts:
        o.select_set(True)
        o.data.update()
    bpy.context.view_layer.objects.active=parts[0]
    if len(parts)>1: bpy.ops.object.join()
    body=parts[0]
    body.name='SM_Eagle_'+label
    bpy.ops.export_scene.fbx(filepath=str(out/(body.name+'.fbx')),use_selection=True,
        mesh_smooth_type='FACE',add_leaf_bones=False,bake_anim=False)
    print('Eagle store',label,round(length,3),round(after,3),len(body.data.polygons))
bpy.ops.wm.save_as_mainfile(filepath=str(out/'EagleStores.blend'))
