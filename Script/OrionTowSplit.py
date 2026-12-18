"""Run from SSW root with Blender 4.1 after OrionTowExport. Preserve original UVs and slot IDs."""
import bpy, bmesh
from pathlib import Path
from mathutils import Vector

out=Path('ArtSource/Tow').resolve()
out.mkdir(exist_ok=True)
for name in ['SM_OrionAircraftTug','NoseGear','LeftGear','RightGear']:
    tug=name.startswith('SM')
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(Path('Saved',name+'.fbx').resolve()))
    ob,=[o for o in bpy.context.scene.objects if o.type=='MESH']
    bpy.context.view_layer.objects.active=ob
    bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
    for i,m in enumerate(ob.data.materials):
        print('SLOT',i,m.name)
        m.name='TowSlot%02d'%i
    bm=bmesh.new()
    bm.from_mesh(ob.data)
    centers=[Vector((x,y,z)) for x,z in [(-1.327,.5844),(1.412,.5842)] for y in [-.898,.898]] if tug else [Vector()]
    groups=[set() for _ in range(len(centers)+1)]
    for v in bm.verts:
        if v.tag:continue
        q=[v]
        v.tag=True
        for p in q:
            for e in p.link_edges:
                a=e.other_vert(p)
                if not a.tag:
                    a.tag=True
                    q.append(a)
        group=0
        if tug:
            for i,c in enumerate(centers):
                if all(abs(a.co.y-c.y)<.402 and (a.co.x-c.x)**2+(a.co.z-c.z)**2<.59**2 for a in q):
                    group=i+1
                    break
        elif len(q)>80 and min(a.co.z for a in q)<-.08:
            group=1
        groups[group].update(a.index for a in q)
    total=0
    for i,g in enumerate(groups):
        assert g
        label=('Tug' if tug else name)+('Frame' if not i else 'Wheel'+str(i))
        mesh=ob.data.copy()
        part=bm.copy()
        bmesh.ops.delete(part,geom=[v for v in part.verts if v.index not in g],context='VERTS')
        if i:bmesh.ops.translate(part,vec=-centers[i-1],verts=list(part.verts))
        part.to_mesh(mesh)
        total+=len(mesh.polygons)
        obj=bpy.data.objects.new(label,mesh)
        bpy.context.collection.objects.link(obj)
        bpy.ops.object.select_all(action='DESELECT')
        obj.select_set(True)
        bpy.context.view_layer.objects.active=obj
        bpy.context.view_layer.update()
        print(label,len(mesh.polygons),list(obj.dimensions))
        if i:assert abs(obj.dimensions.z-(1.168 if tug else .166))<.004
        bpy.ops.export_scene.fbx(filepath=str(out/(label+'.fbx')),use_selection=True,apply_unit_scale=True,add_leaf_bones=False)
    assert total==len(ob.data.polygons)
