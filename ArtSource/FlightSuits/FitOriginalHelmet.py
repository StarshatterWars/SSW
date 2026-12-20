"""Blender 4.1, run from SSW. Inputs are the draped MD exports and UE LOD0 bodies."""
import bpy as b, bmesh, numpy as np, sys
from pathlib import Path
from mathutils import Vector as V, Matrix, geometry
from mathutils.bvhtree import BVHTree
from collections import defaultdict
qa=Path.cwd()/'Saved/OrionQA'
d=qa/'FlightSuits'
out=Path.cwd()/'ArtSource/FlightSuits/Rig'
out.mkdir(exist_ok=True)
b.context.preferences.filepaths.save_version=0

def read(f):
    before=set(b.data.objects)
    b.ops.import_scene.fbx(filepath=str(f),use_anim=False)
    obs=list(set(b.data.objects)-before)
    a=next((o for o in obs if o.type=='ARMATURE'),None)
    m=max((o for o in obs if o.type=='MESH'),key=lambda o:len(o.data.vertices))
    return a,m

def common(m):
    return [m.matrix_world@v.co for v in m.data.vertices]

b.ops.wm.read_factory_settings(use_empty=True)
_,helmet=read(d/'SM_OrionFlightHelmet.fbx')
b.context.view_layer.update()
helmet.data.transform(helmet.matrix_world)
helmet.matrix_world=Matrix.Identity(4)
print('DATA helmet',len(helmet.data.vertices),[s.material.name for s in helmet.material_slots])
for size,suffix in [('Pilot',''),('Zuri','_Zuri')]:
    rig,face=read(d/('SKM_MH_OrionPilot'+suffix+'_FaceMesh.fbx'))
    b.context.view_layer.update()
    shift=.065 if suffix else 0
    skin=common(face)
    tree=BVHTree.FromPolygons(skin,[p.vertices[:] for p in face.data.polygons])
    faces=[p.vertices[:] for p in helmet.data.polygons]
    center=V((0,-.032,1.75))
    for k in [10 if size=="Pilot" else 8]:
        pos=[]
        for v in helmet.data.vertices:
            p=v.co-center
            amount=1+k*.02*min(1,max(.24,(.144-p.z)/.095))
            p.x*=amount;p.y*=amount
            if p.z<0:p.z*=1+k*.023
            pos.append(p+center-V((0,0,shift)))
        hits=BVHTree.FromPolygons(pos,faces).overlap(tree)
        if hits:
            pts=np.array([pos[faces[i][0]] for i,j in hits])
            print('DATA',size,k,len(hits),pts.min(0).round(3),pts.max(0).round(3))
        else:
            print('DATA clear',size,k)
            break
    assert not hits
    m=helmet.copy();m.data=helmet.data.copy()
    b.context.collection.objects.link(m)
    for v,p in zip(m.data.vertices,pos):v.co=p*100
    b.ops.object.select_all(action='DESELECT')
    b.context.view_layer.objects.active=m;m.select_set(True)
    m.name='SM_'+size+'_FlightHelmet'
    b.context.scene.unit_settings.scale_length=.01
    b.ops.export_scene.fbx(filepath=str(out/(m.name+'.fbx')),use_selection=True,object_types={'MESH'},axis_forward='-Y',axis_up='Z',bake_anim=False,mesh_smooth_type='FACE',path_mode='STRIP')
    b.context.scene.unit_settings.scale_length=1
