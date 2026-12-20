"""Blender 4.1 background script. Run from D:/SSW with the local OrionQA guides."""
import bpy, bmesh
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from pathlib import Path
root=Path.cwd()/'ArtSource/FlightSuits'
qa=Path.cwd()/'Saved/OrionQA/FlightSuits'
def balance_seams(mesh):
    """Match paired edge lengths while preserving the interior of each panel."""
    import numpy as np
    from collections import defaultdict
    uv=mesh.uv_layers.active.data
    ids={}
    corners=[]
    for loop in mesh.loops:
        key=(loop.vertex_index,tuple(uv[loop.index].uv))
        corners.append(ids.setdefault(key,len(ids)))
    start=np.array([v for _,v in ids])
    points=start.copy()
    pairs=defaultdict(list)
    for face in mesh.polygons:
        indices=list(face.loop_indices)
        for i,j in zip(indices,indices[1:]+indices[:1]):
            pairs[mesh.loops[i].edge_index].append((corners[i],corners[j]))
    rows=[row for row in pairs.values() if len(row)==2 and set(row[0])!=set(row[1])]
    a,b,c,d=np.array(rows).reshape(-1,4).T
    u,v=np.array([e for row in pairs.values() for e in row]).T
    degree=np.bincount(u)[:,None]
    mesh.calc_loop_triangles()
    tri=np.array([[corners[i] for i in t.loops] for t in mesh.loop_triangles])
    def area():
        p,q,r=points[tri].transpose(1,0,2)
        x,y=q-p,r-p
        return x[:,0]*y[:,1]-x[:,1]*y[:,0]
    minimum=area()*.4
    for step in range(350):
        left,right=points[b]-points[a],points[d]-points[c]
        l=np.linalg.norm(left,axis=1,keepdims=True)
        r=np.linalg.norm(right,axis=1,keepdims=True)
        offset=(l-r)*.2
        for i,j,move in [(a,b,left/l*offset),(c,d,-right/r*offset)]:
            np.add.at(points,i,move)
            np.add.at(points,j,-move)
        delta=points-start
        avg=np.zeros_like(delta)
        np.add.at(avg,u,delta[v])
        points+=.16*(1-step/350)**2*(avg/degree-delta)-.001*delta
        short=minimum-area()
        bad=short>0
        if bad.any():
            ix=tri[bad]
            edges=points[ix[:,[1,2,0]]]-points[ix[:,[2,0,1]]]
            grad=edges[:,:,::-1]*[1,-1]
            scale=short[bad]/np.sum(grad**2,axis=(1,2))
            np.add.at(points,ix,grad*scale[:,None,None])
    worst=np.max(np.abs(l-r)/np.minimum(l,r))
    print('Maximum paired seam mismatch',worst)
    assert worst<.02
    for i,k in enumerate(corners):
        uv[i].uv=points[k]

def draft(size):
    bpy.ops.wm.open_mainfile(filepath=str(root/f'Alliance_{size}.blend'))
    verts=[]; faces=[]; seams=set()
    def add(v):
        verts.append(v.copy())
        return len(verts)-1
    def seam(a,b):
        seams.add(tuple(sorted((a,b))))
    def ring(name,j,n):
        obj=bpy.data.objects[name]
        row=[obj.matrix_world@obj.data.vertices[j*40+k].co for k in range(40)]
        return [row[i*40//n].lerp(row[(i*40//n+1)%40],i*40/n%1) for i in range(n)]
    def strip(a,b,cuts,skip=()):
        for i in range(len(a)):
            if i not in skip:
                k=(i+1)%len(a)
                faces.append([a[i],a[k],b[k],b[i]])
            if i in cuts:
                seam(a[i],b[i])
    t={j:list(map(add,ring('Pressure shell',j,40))) for j in range(1,17)}
    # Split at the front zip and side seams. Leave both armholes open.
    for j in range(1,16):
        strip(t[j],t[j+1],[0,10,30],list(range(7,13))+list(range(27,33)) if 9<=j<15 else [])
    def attach(name,rows,opening,cut):
        n=len(opening)
        for i in range(n):
            seam(opening[i-1],opening[i])
        last=rows[-1]
        def cost(k):
            return sum((last[i]-verts[opening[(i+k)%n]]).length_squared for i in range(n))
        shift=min(range(n),key=cost)
        end=opening[shift:]+opening[:shift]
        if name=='arm':
            rows.append([a.lerp(verts[b],.5) for a,b in zip(last,end)])
        seq=[list(map(add,row)) for row in rows]+[end]
        for a,b in zip(seq,seq[1:]):
            strip(a,b,cut)
    crotch=[]
    for f,d in [(.25,.079),(.5,.093),(.75,.075)]:
        v=verts[t[1][0]].lerp(verts[t[1][20]],f)
        v.z-=d
        crotch.append(add(v))
    for side,s,c in [('l',1,10),('r',-1,30)]:
        hip=t[1][:21]+crotch[::-1] if s==1 else t[1][20:]+[t[1][0]]+crotch
        rows=[ring('Leg '+side,j,24) for j in range(17)]
        for row in rows:
            for p in row:
                p.x=s*max(.007,s*p.x)
        attach('leg',rows,hip,[6,18])
        a,b=c-3,c+3
        # Reverse the rim at attachment so the two faces traverse each seam in opposite directions.
        hole=t[9][a:b]+[t[j][b] for j in range(9,15)]+t[15][b:a:-1]+[t[j][a] for j in range(15,9,-1)]
        rows=[ring('Sleeve '+side,j,24) for j in range(11)]
        attach('arm',rows,hole[::-1],[0,12])
    mesh=bpy.data.meshes.new(size)
    mesh.from_pydata(verts,[],faces)
    mesh.update()
    for e in mesh.edges:
        e.use_seam=e.key in seams
    bm=bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.delete(bm,geom=[v for v in bm.verts if not v.link_faces],context='VERTS')
    assert all(e.is_boundary or e.is_contiguous for e in bm.edges)
    bm.to_mesh(mesh)
    bm.free()
    avatar=qa/('MH_OrionPilot'+('_Zuri' if size=='Zuri' else '')+'_cm.obj')
    av=[]; af=[]
    with avatar.open() as src,(qa/f'{size}_Avatar_mm.obj').open('w') as out:
        for line in src:
            if line.startswith('v '):
                x,y,z=[float(v)/100 for v in line.split()[1:]]
                # The original cm avatars face +Y. Match the Blender guides facing -Y.
                x,y=-x,-y
                av.append(Vector((x,y,z)))
                print('v',x*1000,z*1000,-y*1000,file=out)
            elif line.startswith('f '):
                ids=[int(i.split('/')[0]) for i in line.split()[1:]]
                af.append([i-1 for i in ids])
                print('f',*ids,file=out)
    body=BVHTree.FromPolygons(av,af)
    neighbors=[set() for v in mesh.vertices]
    for edge in mesh.edges:
        i,j=edge.vertices
        neighbors[i].add(j)
        neighbors[j].add(i)
    base=[v.co.copy() for v in mesh.vertices]
    for i,p in enumerate(base):
        if p.z>1.4 and abs(p.x)>.085:
            p.z+=.024*min(1,(p.z-1.4)/.08)*min(1,(abs(p.x)-.085)/.05)
            mesh.vertices[i].co=p
    mesh.update()
    normals=[v.normal.copy() for v in mesh.vertices]
    # Relax displaced vertices while keeping the original outward directions.
    for step in range(23):
        tree=BVHTree.FromPolygons([v.co for v in mesh.vertices],[p.vertices[:] for p in mesh.polygons])
        bad={v for i,j in tree.overlap(body) for v in mesh.polygons[i].vertices}
        delta=[]
        for v in mesh.vertices:
            p,n,idx,dist=body.find_nearest(v.co)
            gap=(v.co-p).dot(n)
            shift=0
            if v.normal.dot(n)>.1:
                shift=max(0,.009-gap)
            if v.index in bad:
                shift=max(shift,.006)
            delta.append(v.co-base[v.index]+normals[v.index]*min(shift,.01))
        for i,v in enumerate(mesh.vertices):
            avg=sum((delta[j] for j in neighbors[i]),Vector())/len(neighbors[i])
            v.co=base[i]+delta[i].lerp(avg,.42 if step<20 else .13)
            if base[i].z<.84 and abs(base[i].x)>.001:
                v.co.x=(1 if base[i].x>0 else -1)*max(.004,v.co.x*(1 if base[i].x>0 else -1))
        mesh.update()
    print('max adjustment',max(v.length for v in delta))
    ob=bpy.data.objects.new(size,mesh)
    bpy.context.collection.objects.link(ob)
    bpy.ops.object.select_all(action='DESELECT')
    ob.select_set(True)
    bpy.context.view_layer.objects.active=ob
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.unwrap(method='ANGLE_BASED',margin=.012)
    bpy.ops.uv.average_islands_scale()
    bpy.ops.uv.pack_islands(margin=.012,rotate=True)
    bpy.ops.object.mode_set(mode='OBJECT')
    balance_seams(mesh)
    mesh.calc_loop_triangles()
    uv=mesh.uv_layers.active.data
    flipped=0
    for tri in mesh.loop_triangles:
        a,b,c=[uv[i].uv for i in tri.loops]
        flipped+=int((b-a).cross(c-a)<=0)
    tree=BVHTree.FromPolygons([v.co for v in mesh.vertices],[p.vertices[:] for p in mesh.polygons])
    overlaps=[(a,b) for a,b in tree.overlap(tree) if a<b and not set(mesh.polygons[a].vertices).intersection(mesh.polygons[b].vertices)]
    print(size,'flips',flipped,'overlap',len(overlaps),overlaps[:4], 'bounds',ob.dimensions[:])

    hit=set(i for i,j in tree.overlap(body))
    from bpy_extras.mesh_utils import mesh_linked_uv_islands
    assert not flipped and not overlaps and not hit and len(mesh_linked_uv_islands(mesh))==11
    bpy.ops.wm.obj_export(filepath=str(root/f'{size}_Shell_mm.obj'),export_selected_objects=True,export_materials=False,export_normals=False,forward_axis='NEGATIVE_Z',up_axis='Y',global_scale=1000)
for size in ['Pilot','Zuri']:
    draft(size)
