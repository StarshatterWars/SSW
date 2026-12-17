"""Enlarge the existing D01 and D02 openings of the final Orion hull."""
from pathlib import Path
import bpy,bmesh,json
from mathutils.bvhtree import BVHTree
from mathutils import Vector
src=Path(__file__).resolve().parents[1]/'ArtSource/Assets/Orion/Windows'
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(src/'OrionHullTwoDorsalWindows.fbx'))
h=next(x for x in bpy.context.scene.objects if x.type=='MESH')
h.name='OrionHullCommandWindows'
me=bmesh.new()
me.from_mesh(h.data)
me.transform(h.matrix_world)
h.matrix_world.identity()
panes=[]
for aft,deck in ((True,2),(False,2),(False,1)):
    file='bridge_windows' if aft else 'forward_bridge_windows'
    a,b,lo,hi=(197.03,204.43,197.45,203.9) if aft else (165.65,173.39,166.05,173.05)
    if deck==1:a,b,lo,hi=173.85,178.8,174.05,178.65
    xmin,xmax=(-717.5,-682.5) if aft else (18.,78.)
    row=[v for v in json.loads((src/(file+'.json')).read_text()) if v['deck']==deck]
    oldlo,oldhi=row[0]['low'],row[0]['high']
    def local(v):
        return xmin-2<v.x<xmax+2 and (54<abs(v.y)<92 if aft else 32<abs(v.y)<41) and a-.1<v.z<b+.1
    # Add control edges so only the band between deck slabs deforms.
    for axis,values in [(0,[xmin-1,xmin,xmax,xmax+1]),(2,[a,oldlo,oldhi,b])]:
        for value in values:
            faces={f for f in me.faces if min(v.co.x for v in f.verts)<xmax+2 and max(v.co.x for v in f.verts)>xmin-2 and
                   min(v.co.z for v in f.verts)<b+.1 and max(v.co.z for v in f.verts)>a-.1}
            geo=set(faces)
            for f in faces:geo.update(f.verts);geo.update(f.edges)
            n=Vector((0,0,0));n[axis]=1
            bmesh.ops.bisect_plane(me,geom=list(geo),plane_co=n*value,plane_no=n,dist=.00002)
    # Share the space between adjacent panes, keeping a 10 cm mullion.
    centers=sorted({r['x'] for r in row})
    pitch=centers[1]-centers[0]
    wide=pitch-.10
    oldwidth=row[0]['width']
    edges=[(xmin,xmin)]+[(x+side*oldwidth/2,x+side*wide/2) for x in centers for side in (-1,1)]+[(xmax,xmax)]
    for vert in me.verts:
        v=vert.co
        if not local(v) or v.z<=a or v.z>=b:continue
        factor=min(1.,v.x-xmin+1,xmax+1-v.x)
        if factor<=0:continue
        # Fade to the original slab edge outside the glazing strip.
        weight=max(0.,min(1.,(v.z-a)/(oldlo-a),(b-v.z)/(b-oldhi)))
        for (l,pl),(r,pr) in zip(edges,edges[1:]):
            if l<=v.x<=r:
                dx=weight*(pl+(v.x-l)*(pr-pl)/(r-l)-v.x)
                v.y+=dx*next(t.get('slopeYPerX',0.) for t in row if t['side']*v.y>0)
                v.x+=dx
                break
        for start,end,bottom,top in [(a,oldlo,a,lo),(oldlo,oldhi,lo,hi),(oldhi,b,hi,b)]:
            if v.z<=end:
                dz=(bottom+(v.z-start)*(top-bottom)/(end-start)-v.z)*factor
                slope=next(r['slopeYPerZ'] for r in row if r['side']*v.y>0)
                v.y+=dz*slope
                v.z+=dz
                break
    for r in row:
        r['interiorY']+=r['slopeYPerZ']*(lo+hi-oldlo-oldhi)/2
        r.update(low=lo,high=hi,width=round(wide,3))
        panes.append(r)
me.normal_update()
bmesh.ops.triangulate(me,faces=list(me.faces))
tree=BVHTree.FromBMesh(me)
for r in panes:
    for i in (-.497,-.25,0,.25,.497):
        for j in (.02,.15,.5,.85,.98):
            x,z=r['x']+i*r['width'],r['low']+j*(r['high']-r['low'])
            hit,_,index,_=tree.ray_cast((x,r['side']*102,z),(0,-r['side'],0),102-(50 if x<0 else 31))
            if hit is not None:
                me.faces.ensure_lookup_table()
                raise AssertionError((x,z,hit,[v.co[:] for v in me.faces[index].verts]))
assert len(panes)==28
me.to_mesh(h.data)
me.free()
h.data.update()
bpy.ops.export_scene.fbx(filepath=str(src/(h.name+'.fbx')),use_selection=True,object_types={'MESH'},add_leaf_bones=False,bake_anim=False,mesh_smooth_type='FACE')
(src/'command_windows.json').write_text(json.dumps(panes,indent=2)+'\n')
print('OBS verified',len(panes),h.dimensions[:])
