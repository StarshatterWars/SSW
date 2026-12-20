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

def tailor_trousers(m,size):
    # Fall outside the duty boot, with a shallow break over the instep (cm).
    for v in m.data.vertices:
        p=v.co
        if p.z>=46:continue
        side=1 if p.x>0 else -1
        t=min(1.,max(0.,(46-p.z)/22))
        t=t*t*(3.-2.*t)
        axis=(14.1 if size=='Pilot' else 13.6)+.034*(p.z-12.)
        dx=abs(p.x)-axis
        dy=p.y-(1.7-.093*(p.z-12.))
        r=max(.01,(dx*dx+.75*dy*dy)**.5)
        radius=(8.25 if size=='Pilot' else 7.95)+.006*(p.z-12.)
        scale=1+t*.94*(radius/r-1.)
        p.x+=side*dx*(scale-1.)
        p.y+=dy*(scale-1.)
        p.z+=min(1.,max(0.,(18.-p.z)/9.))*max(-.6,min(1.,-dy/8.))
    m.data.update()

def finish_duty_boot(part,size):
    # Extend the two open boot rims into padded, turned-in collars. Preserve donor foot weights.
    bm=bmesh.new()
    bm.from_mesh(part.data)
    bmesh.ops.remove_doubles(bm,verts=list(bm.verts),dist=.002)
    uv=bm.loops.layers.uv.active
    for side in (-1,1):
        top=max((v for v in bm.verts if side*v.co.x>0),key=lambda v:v.co.z)
        pending=[top];rim=set()
        while pending:
            v=pending.pop()
            if v in rim:continue
            rim.add(v)
            pending.extend(e.other_vert(v) for e in v.link_edges if e.is_boundary)
        assert len(rim)==20 and min(v.co.z for v in rim)>12
        center=V((side*(14.1 if size=='Pilot' else 13.6),1.7,0))
        ring={v:v for v in rim}
        deform=bm.verts.layers.deform.active
        for ratio,zshift in [(1.02,.33),(.96,.64),(.77,.62),(.56,.22),(.41,-.9)]:
            nxt={}
            for v in rim:
                p=center+(v.co-center)*ratio
                p.z=v.co.z+zshift
                new=bm.verts.new(p)
                for index,value in v[deform].items():new[deform][index]=value
                nxt[v]=new
            edges=[e for e in bm.edges if e.is_boundary and all(v in rim for v in e.verts)] if ring[top]==top else None
            if edges:
                pairs=[(e.link_loops[0].link_loop_next.vert,e.link_loops[0].vert) for e in edges]
                assert len(pairs)==20
            for a,c in pairs:
                face=bm.faces.new((ring[a],ring[c],nxt[c],nxt[a]))
                face.smooth=True
                for loop,offset in zip(face.loops,((0,0),(.005,0),(.005,.003),(0,.003))):
                    loop[uv].uv=(.011+offset[0],.011+offset[1])
            ring=nxt
    bm.normal_update()
    bm.to_mesh(part.data);bm.free()

def fit_neck(p,size):
    # Fit against the lower edge of the separate MetaHuman face mesh in metres.
    if p.z<1.32 or abs(p.x)>.275:return
    def smooth(x):
        t=min(1,max(0,x))
        return t*t*(3-2*t)
    male=size=='Pilot'
    rise=smooth((p.z-(1.405 if male else 1.369))/.123)
    fall=1-smooth((abs(p.x)-.10)/.166)
    collar=smooth((p.z-(1.538 if male else 1.504))/.022)*(1-smooth((abs(p.x)-.068)/.036))
    p.x*=1+collar*(.26 if male else .16)
    p.y=(p.y-.016)*(1+collar*.24)+.016
    p.z+=rise*fall*((.061 if male else .035)+.013*smooth((p.y+.026)/.082))+.013*collar

def finish_flight_rim(mesh,m,size):
    # Work from the sewn boundary in centimetres. Follow the outside face winding
    # so the turned hem shares the neckline rather than intersecting the shell.
    from math import pi,cos,sin
    pilot=size=='Pilot'
    top=167.3 if pilot else 160.1
    rx,ry=(8.85,8.75) if pilot else (8.15,8.3)
    edges=[e for e in mesh.edges if e.is_boundary and min(v.co.z for v in e.verts)>top-2.5]
    start=max((v for e in edges for v in e.verts),key=lambda v:v.co.y)
    following={e.link_loops[0].vert:e.link_loops[0].link_loop_next.vert for e in edges}
    ring=[start]
    while following[ring[-1]]!=start:
        assert len(ring)<len(edges)
        ring.append(following[ring[-1]])
    assert 55<len(ring)<100
    sign=1 if ring[1].co.x>start.co.x else -1
    phase=np.arctan2(start.co.x/rx,(start.co.y-2.)/ry)
    angles=[phase+sign*i*2*pi/len(ring) for i in range(len(ring))]
    def point(a,inset=0,rise=0):
        return V(((rx-inset)*sin(a),2.+(ry-inset)*cos(a),top-1.45*max(0.,-cos(a))**3+rise))
    # Ease the adjustment into the existing folds over the next seven edge loops.
    offsets={v:point(a)-v.co for v,a in zip(ring,angles)}
    front=set(ring)
    for step in range(1,8):
        front={e.other_vert(v) for v in front for e in v.link_edges if e.other_vert(v) not in offsets}
        for v in sorted(front,key=lambda x:x.index):
            near=[offsets[e.other_vert(v)] for e in v.link_edges if e.other_vert(v) in offsets and e.other_vert(v) not in front]
            offsets[v]=sum(near,V())*((8-step)/(9-step)/len(near))
    for v,shift in offsets.items():
        v.co+=shift
    uv=mesh.loops.layers.uv.active
    weights=mesh.verts.layers.deform.active
    neck=m.vertex_groups['neck_01'].index
    # Ease the lower neck into the back panel. The cropped reference body
    # otherwise transfers the head turn onto the shoulders and bunches the seam.
    spine=m.vertex_groups['spine_04'].index
    def smooth(t):
        t=max(0.,min(1.,t))
        return t*t*(3.-2.*t)
    seam=top-6.6
    area={}
    for v in mesh.verts:
        x,y,z=v.co
        if z<seam-10 or abs(x)>20:continue
        neck_share=v[weights].get(neck,0.)
        keep=smooth((z-seam+2.8)/7.)*(1-smooth((abs(x)-9.)/6.))
        shift=neck_share*(1.-keep)*smooth((z-seam+10.)/5.)
        if shift>0:
            skin=dict(v[weights].items())
            skin[neck]-=shift
            skin[spine]=skin.get(spine,0.)+shift
            skin=sorted(((k,w) for k,w in skin.items() if w>1e-6),key=lambda a:-a[1])[:8]
            total=sum(w for k,w in skin)
            v[weights].clear()
            for k,w in skin:v[weights][k]=w/total
        influence=smooth((y-1.)/6.)*smooth((z-seam+6.)/4.)*smooth((top-z-1.)/3.)*smooth((17.-abs(x))/6.)
        if influence>0:area[v]=influence
    for _ in range(10):
        change={v:(sum((e.other_vert(v).co for e in v.link_edges),V())/len(v.link_edges)-v.co)*(.5*influence)
                for v,influence in area.items()}
        for v,d in change.items():v.co+=d
    previous=ring
    # Narrow double turn in the flight webbing swatch. No separate floating shell.
    for k,(inset,rise) in enumerate(((.09,.12),(.28,.12),(.38,0.),(.40,-.82))):
        row=[mesh.verts.new(point(a,inset,rise)) for a in angles]
        for v in row:v[weights][neck]=1.
        for i in range(len(row)):
            j=(i+1)%len(row)
            face=mesh.faces.new((previous[j],previous[i],row[i],row[j]))
            face.smooth=True
            for loop,(u,t) in zip(face.loops,((i+1,k),(i,k),(i,k+1),(i+1,k+1))):
                loop[uv].uv=((492+102*u/len(row))/1536,1-(28-3*t)/1536)
        previous=row

def tailor_flight_suit(m,rig,tree,tri,positions,weights,names):
    mesh=bmesh.new()
    mesh.from_mesh(m.data)
    skin=mesh.verts.layers.deform.active
    hip=rig.data.bones['pelvis'].head_local.z
    def smooth(t):
        t=max(0.,min(1.,t))
        return t*t*(3.-2.*t)
    # Locate each trouser leg by connectivity. The inner seams can cross
    # the centre plane, so choosing the nearest leg by X swaps influences.
    split=hip-19.
    def trouser_sides():
        remaining={v for v in mesh.verts if v.co.z<split}
        sides={}
        while remaining:
            stack=[remaining.pop()]
            leg=set(stack)
            while stack:
                vtx=stack.pop()
                for edge in vtx.link_edges:
                    n=edge.other_vert(vtx)
                    if n in remaining:
                        remaining.remove(n)
                        stack.append(n)
                        leg.add(n)
            sign=1 if sum(v.co.x for v in leg)>0 else -1
            sides.update(dict.fromkeys(leg,sign))
        assert set(sides.values())=={-1,1}
        return sides
    sides=trouser_sides()
    # Fit to the body surface with 6 mm of ease. Sample the body skinning
    # at the same location so the crotch folds with the thighs on high steps.
    area={}
    group={g.name:g.index for g in m.vertex_groups}
    for v in mesh.verts:
        x,y,z=v.co
        t=smooth((z-hip+40)/11)*smooth((hip+6-z)/9)*smooth((27-abs(x))/5)
        if t<=0:continue
        sign=sides.get(v)
        p=v.co*.01
        if sign:p.x=sign*max(.013,abs(p.x))
        point,normal,index,_=tree.find_nearest(p)
        target=point*100+normal*.6
        if sign:target.x=sign*max(.45,sign*target.x)
        v.co=v.co.lerp(target,t)
        area[v]=t
        a,c,e=tri[index][:3]
        bary=geometry.barycentric_transform(point,positions[a],positions[c],positions[e],
            V((1,0,0)),V((0,1,0)),V((0,0,1)))
        w=weights[[a,c,e]].T@np.maximum(np.array(bary),0)
        for i,value in list(v[skin].items()):v[skin][i]=value*(1-t)
        for j in np.flatnonzero(w>.0001):
            if names[j] in group:
                i=group[names[j]]
                v[skin][i]=v[skin].get(i,0.)+float(w[j])*t
    # Relax the surface and weights along cloth edges, including the gusset.
    for _ in range(8):
        updates={}
        for v,t in area.items():
            near=[e.other_vert(v) for e in v.link_edges]
            mix=.52*t
            vals=defaultdict(float)
            for n in near:
                for i,w in n[skin].items():vals[i]+=w*mix/len(near)
            for i,w in v[skin].items():vals[i]+=w*(1.-mix)
            updates[v]=(v.co.lerp(sum((n.co for n in near),V())/len(near),mix),vals)
        for v,(pos,vals) in updates.items():
            v.co=pos
            sign=sides.get(v)
            if sign:
                wrong='_r' if sign>0 else '_l'
                for i,w in list(vals.items()):
                    name=m.vertex_groups[i].name
                    if name.startswith('thigh') and name.endswith(wrong):
                        vals[group[name[:-1]+('l' if sign>0 else 'r')]]+=vals.pop(i)
            ranked=sorted(vals.items(),key=lambda p:-p[1])[:8]
            total=sum(w for _,w in ranked)
            assert total>0
            v[skin].clear()
            for i,w in ranked:
                if w>0:v[skin][i]=w/total
    # Recheck vertices moved across the split plane by relaxation.
    for v,sign in trouser_sides().items():
        wrong='_r' if sign>0 else '_l'
        for i,w in list(v[skin].items()):
            name=m.vertex_groups[i].name
            if name.startswith('thigh') and name.endswith(wrong):
                target=group[name[:-1]+('l' if sign>0 else 'r')]
                v[skin][target]=v[skin].get(target,0.)+w
                del v[skin][i]
    # Centre both sleeve hems on the wrist axis and cover the open glove edge.
    for side,suffix in ((1,'l'),(-1,'r')):
        wrist=rig.data.bones['hand_'+suffix].head_local.copy()
        axis=(wrist-rig.data.bones['lowerarm_'+suffix].head_local).normalized()
        rim=[v for v in mesh.verts if v.is_boundary and v.co.x*side>33 and (v.co-wrist).length<15]
        assert len(rim)>=20
        center=sum((v.co for v in rim),V())/len(rim)
        dest=wrist-axis*1.65
        shift=dest-center
        for v in mesh.verts:
            if v.co.x*side<30:continue
            diff=v.co-center
            along=diff.dot(axis)
            if along< -14 or diff.length>18:continue
            radius=diff-axis*along
            t=smooth((along+14)/12)
            v.co+=t*(shift+radius.normalized()*(5.65-radius.length)*smooth((along+7)/6))
    mesh.normal_update()
    mesh.to_mesh(m.data)
    mesh.free()
    m.data.update()

def tuck_gauntlets(m,rig):
    for side,suffix in ((1,'l'),(-1,'r')):
        wrist=rig.data.bones['hand_'+suffix].head_local.copy()
        axis=(wrist-rig.data.bones['lowerarm_'+suffix].head_local).normalized()
        for v in m.data.vertices:
            if v.co.x*side<0:continue
            delta=v.co-wrist
            along=delta.dot(axis)
            if along>=1:continue
            radius=delta-axis*along
            blend=min(1.,(1.-along)/5.)
            v.co-=radius.normalized()*max(0.,radius.length-4.15)*blend*blend*(3.-2.*blend)
    m.data.update()

def flight_neckline(m,size):
    mesh=bmesh.new()
    mesh.from_mesh(m.data)
    finish_flight_rim(mesh,m,size)
    bmesh.ops.triangulate(mesh,faces=list(mesh.faces))
    mesh.normal_update()
    mesh.to_mesh(m.data)
    mesh.free()
    m.data.update()

def shoulder_boards(m,size):
    # Conform each piped shoulder board to the fabric. Interpolate the underlying
    # triangle's weights so it follows the cloth throughout the seated motion.
    mesh=bmesh.new()
    mesh.from_mesh(m.data)
    bmesh.ops.triangulate(mesh,faces=list(mesh.faces))
    mesh.faces.ensure_lookup_table()
    triangles=list(mesh.faces)
    tree=BVHTree.FromBMesh(mesh)
    skin=mesh.verts.layers.deform.active
    uv=mesh.loops.layers.uv.active
    for side in (-1,1):
        rows=[]
        for i in range(13):
            row=[]
            for j in range(5):
                x=side*(9.6+i*.94+(.48 if i==0 and j in (0,4) else 0))
                y=1.6+(j-2)*1.28
                hit,_,index,_=tree.ray_cast(V((x,y,183)),V((0,0,-1)))
                assert hit is not None and hit.z>143
                tri=triangles[index].verts
                bary=geometry.barycentric_transform(hit,*(v.co for v in tri),V((1,0,0)),V((0,1,0)),V((0,0,1)))
                weights=defaultdict(float)
                for k,v in enumerate(tri):
                    for g,w in v[skin].items():weights[g]+=max(0,bary[k])*w
                top=sorted(weights.items(),key=lambda t:-t[1])[:8]
                total=sum(w for _,w in top)
                lift=.55 if i in (0,12) or j in (0,4) else .88
                vertex=mesh.verts.new(hit+V((0,0,lift)))
                for g,w in top:
                    if w:vertex[skin][g]=w/total
                row.append(vertex)
            rows.append(row)
        for i in range(12):
            for j in range(4):
                corners=[(i,j),(i+1,j),(i+1,j+1),(i,j+1)]
                if side<0:corners.reverse()
                face=mesh.faces.new([rows[a][b_] for a,b_ in corners])
                for loop,(a,b_) in zip(face.loops,corners):
                    loop[uv].uv=((490+9*a)/1536,1-(10+8*b_)/1536)
    # Double-sided stand collar with a rolled top and a split below the jaw.
    from math import pi,cos,sin
    neck=m.vertex_groups['neck_01'].index
    pilot=size=='Pilot'
    rows=[]
    for i in range(49):
        t=.045+(2*pi-.09)*i/48
        row=[]
        for level,(radius,z) in enumerate(((1.14,-7),(1.,0),(.97,.37),(.91,.3),(.89,-5.8))):
            front=max(0,cos(t))
            v=mesh.verts.new(V(((8.9 if pilot else 8.1)*radius*sin(t),
                1.25-(9.5 if pilot else 8.7)*radius*cos(t),
                (166.8 if pilot else 160.6)+z-2.4*front**3)))
            v[skin][neck]=1.
            row.append(v)
        rows.append(row)
    for i in range(48):
        for j in range(4):
            indices=[(i,j),(i+1,j),(i+1,j+1),(i,j+1)]
            f=mesh.faces.new([rows[a][k] for a,k in indices])
            for loop,(a,k) in zip(f.loops,indices):
                loop[uv].uv=((490+108*a/48)/1536,1-(38,14,10,15,32)[k]/1536)
    mesh.normal_update()
    mesh.to_mesh(m.data)
    mesh.free()
    m.data.update()


def flight_patch(garment,size,raise_cm=0,tape=False):
    # Independent 90 mm embroidered disc. Sample the jacket, not the naked torso.
    from math import pi,sin,cos
    g=garment.data
    g.calc_loop_triangles()
    tris=[list(t.vertices) for t in g.loop_triangles]
    tree=BVHTree.FromPolygons([v.co for v in g.vertices],tris,all_triangles=True)
    points=[];uv=[];weights=[];faces=[]
    count=48
    for ring,r in enumerate([0,.75,1.5,2.25,3.,3.65,4.,4.22,4.38,4.5,4.52]):
        for n in range(count if ring else 1):
            dx=r*cos(n*2*pi/count)
            dz=r*sin(n*2*pi/count)
            cx=9.25 if size=='Pilot' else 8.5
            if tape and r:
                # Map the circular rings to rectangular rows, keeping rim stitches on the perimeter.
                s=(r/4.52)/max(abs(dx),abs(dz))
                dx*=s*4.63
                dz*=s*1.52
            start=V(((cx if tape else -cx)+dx,-40,(141 if size=='Pilot' else 136)+raise_cm+dz))
            hit,_,idx,_=tree.ray_cast(start,V((0,1,0)))
            assert hit is not None and hit.y<0
            vs=[g.vertices[k] for k in tris[idx]]
            coeff=geometry.barycentric_transform(hit,*(v.co for v in vs),V((1,0,0)),V((0,1,0)),V((0,0,1)))
            w=defaultdict(float)
            for j,v in enumerate(vs):
                for group in v.groups:w[group.group]+=max(0,coeff[j])*group.weight
            selected=sorted(w.items(),key=lambda p:-p[1])[:8]
            total=sum(val for _,val in selected)
            weights.append([(k,val/total) for k,val in selected if val>0])
            lift=.32 if r<4 else .44 if r<4.5 else .26 if r==4.5 else .035
            if tape:lift=.23 if r<4 else .30 if r<4.5 else .16 if r==4.5 else .035
            points.append(hit+V((0,-lift,0)))
            uv.append((.5+dx/9.26,.5+dz/3.04) if tape else (.5+dx/9.2,.5+dz/9.2))
            if ring:
                a=1+(ring-1)*count+n
                c=1+(ring-1)*count+(n+1)%count
                faces.append((0,a,c) if ring==1 else (a-count,a,c,c-count))
    data=b.data.meshes.new('Squadron')
    data.from_pydata(points,[],faces)
    layer=data.uv_layers.new()
    for l in data.loops:layer.data[l.index].uv=uv[l.vertex_index]
    for face in data.polygons:face.use_smooth=True
    obj=b.data.objects.new('Squadron',data)
    b.context.collection.objects.link(obj)
    groups=[obj.vertex_groups.new(name=vg.name) for vg in garment.vertex_groups]
    for i,row in enumerate(weights):
        for k,val in row:groups[k].add([i],val,'REPLACE')
    data.update()
    return obj

def build(size):
    b.ops.wm.read_factory_settings(use_empty=True)
    b.context.preferences.filepaths.save_version=0
    suffix='' if size=='Pilot' else '_Zuri'
    rig,body=read(qa/('MH_OrionPilot'+suffix+'.fbx'))
    b.context.view_layer.update()
    positions=common(body)
    tri=[p.vertices[:] for p in body.data.polygons]
    tree=BVHTree.FromPolygons(positions,tri)
    names=[j.name for j in rig.data.bones]
    assert len(names)==341
    bones={n:rig.matrix_world@rig.data.bones[n].matrix_local for n in names}
    groups=[names.index(g.name) for g in body.vertex_groups]
    weights=np.zeros((len(positions),len(names)),dtype='f')
    for v in body.data.vertices:
        for g in v.groups: weights[v.index,groups[g.group]]=g.weight
    # Use centimetres on both armature and mesh for FBX, keeping root scale at unity.
    b.context.scene.unit_settings.scale_length=.01
    rig.matrix_world=Matrix.Identity(4)
    rig.name='root'
    b.context.view_layer.update()
    def export(m,label,material):
        m.name=label
        m.data.name=label
        m.data.materials.clear()
        mat=b.data.materials.new(material)
        m.data.materials.append(mat)
        if material.startswith('T_'):
            mat.use_nodes=True
            nt=mat.node_tree
            tex=nt.nodes.new("ShaderNodeTexImage")
            tex.image=b.data.images.load(str(out.parent/(material[2:]+'.png')))
            tex.image.pack()
            nt.links.new(tex.outputs[0],nt.nodes['Principled BSDF'].inputs['Base Color'])
        for p in m.data.polygons: p.material_index=0
        m.parent=rig
        m.matrix_parent_inverse=Matrix.Identity(4)
        m.matrix_basis=Matrix.Identity(4)
        m.modifiers.clear()
        mod=m.modifiers.new('MetaHuman','ARMATURE')
        mod.object=rig
        b.ops.object.select_all(action='DESELECT')
        m.select_set(True);rig.select_set(True)
        b.context.view_layer.objects.active=rig
        b.context.view_layer.update()
        assert all(0<len(v.groups)<=8 and abs(sum(g.weight for g in v.groups)-1)<.00001 for v in m.data.vertices)
        print('DATA export',label,len(m.data.vertices),m.dimensions[:],flush=True)
        b.ops.export_scene.fbx(filepath=str(out/(label+'.fbx')),use_selection=True,object_types={'ARMATURE','MESH'},
            apply_unit_scale=True,add_leaf_bones=False,bake_anim=False,axis_forward='-Y',axis_up='Z',
            use_mesh_modifiers=False,mesh_smooth_type='FACE',path_mode='STRIP')
    def assign(m,W):
        m.vertex_groups.clear()
        for j in np.flatnonzero(np.max(W,axis=0)>0):
            group=m.vertex_groups.new(name=names[j])
            for i in np.flatnonzero(W[:,j]>0):
                group.add([int(i)],float(W[i,j]),'REPLACE')
    def tidy(W):
        keep=np.argpartition(W,-8,axis=1)[:,-8:]
        vals=np.take_along_axis(W,keep,axis=1)
        W.fill(0)
        np.put_along_axis(W,keep,vals,axis=1)
        W[W<.002]=0
        W/=W.sum(axis=1,keepdims=True)
        return W
    for faction in ('Alliance','Marakan','Duty'):
        duty=faction=='Duty'
        stem=faction+'_'+size+'_Flight'
        b.ops.wm.obj_import(filepath=str(out/(stem.replace('Duty','Alliance')+'_Drape.obj')),forward_axis='NEGATIVE_Z',up_axis='Y',global_scale=.001)
        m=b.context.selected_objects[0]
        m.data.transform(m.matrix_world)
        m.matrix_world=Matrix.Identity(4)
        bm=bmesh.new();bm.from_mesh(m.data)
        bmesh.ops.remove_doubles(bm,verts=list(bm.verts),dist=.00008)
        # Conceal trouser ends inside the flight boot gasket. Keep the complete MD legs in source.
        bmesh.ops.bisect_plane(bm,geom=list(bm.verts)+list(bm.edges)+list(bm.faces),plane_co=(0,0,.12 if duty else .16),plane_no=(0,0,1),clear_inner=True,dist=.00001)
        bm.to_mesh(m.data);bm.free()
        m.data.update()
        W=np.zeros((len(m.data.vertices),len(names)),dtype='f')
        for vert in m.data.vertices:
            p=vert.co.copy()
            if duty:
                if p.z<.45:
                    # Centre the drape on each boot before fitting the straight hem.
                    p.z-=.064*min(1,(.45-p.z)/.27)
                    side=1 if p.x>0 else -1
                    t=min(1,max(0,(.295-p.z)/.14))
                    t=t*t*(3-2*t)
                    pilot=size=='Pilot'
                    p.x+=(side*(.141 if pilot else .136)+.55*(p.x-side*(.155 if pilot else .144))-p.x)*t
                    p.y+=(.017+.59*(p.y+.011)-p.y)*t
                if p.z>1.48:
                    p.z=1.48+(p.z-1.48)*.84
                fit_neck(p,size)
            elif p.z<.72:
                side=1 if p.x>0 else -1
                p.z-=.052*min(1,max(0,(.4-p.z)/.22))
                tuck=min(1,max(0,(.32-p.z)/.077))
                center=V((side*.135,-.012,p.z))
                knee=max(0,1-abs(p.z-.535)/.18)
                p=center+(p-center)*(1-.19*knee-.42*tuck)
                p.y+=.030*tuck
                if p.y>0:p.y*=1-.24*knee
                if p.z<.4:p.x+=side*.004*tuck
            if not duty and faction=='Alliance':
                fit_neck(p,size)
            elif not duty:
                collar=1.48 if size=='Zuri' else 1.53
                if p.z>collar and abs(p.x)<.115:
                    p.z-=.41*(p.z-collar)*max(0,min(1,(.115-abs(p.x))/.06))*max(0,min(1,-p.y/.035))
            if size=='Zuri' and abs(p.x)<.22:
                p.x*=1-.06*max(0,1-abs(p.z-.94)/.09)
            point,normal,index,dist=tree.find_nearest(p)
            a,c,e=tri[index][:3]
            bary=geometry.barycentric_transform(point,positions[a],positions[c],positions[e],V((1,0,0)),V((0,1,0)),V((0,0,1)))
            w=weights[[a,c,e]].T@np.maximum(np.array(bary),0)
            # The cropped body FBX has no neck vertices above the shoulder line.
            neck=bones['neck_01'].translation.z
            mix=max(0,min(1,(p.z-neck+.095)/.093)) if abs(p.x)<.148 else 0
            w*=1-mix
            w[names.index('neck_01')]+=mix
            W[vert.index]=w
            vert.co=p*100
        # Smooth across welded seams, limiting diffusion to adjacent fabric.
        edges=np.array([list(e.vertices) for e in m.data.edges])
        a,c=np.vstack((edges,edges[:,::-1])).T
        count=np.bincount(a,minlength=len(W))
        assert count.min()>0
        for k in range(6):
            avg=np.zeros_like(W)
            for j in np.flatnonzero(W.max(axis=0)>0):
                avg[:,j]=np.bincount(a,weights=W[c,j],minlength=len(W))/count
            W=.52*W+.48*avg
        assign(m,tidy(W))
        for p in m.data.polygons:p.use_smooth=True
        if duty:
            tailor_trousers(m,size)
            shoulder_boards(m,size)
            export(m,'SKM_'+size+'_Duty','Duty')
            import runpy
            runpy.run_path(str(out.parent/'CommandPins.py'))['pins'](m,size,export)
        else:
            tailor_flight_suit(m,rig,tree,tri,positions,weights,names)
            if faction=='Alliance':flight_neckline(m,size)
            export(m,'SKM_'+stem,'T_'+stem)
            if faction=='Alliance':
                export(flight_patch(m,size),'SKM_'+size+'_Squadron','Squadron')
                export(flight_patch(m,size,6),'SKM_Alliance_'+size+'_Squadron','Squadron')
                export(flight_patch(m,size,6,True),'SKM_Alliance_'+size+'_NameTape','NameTape')
            else:
                export(flight_patch(m,size,0,True),'SKM_'+size+'_NameTape','NameTape')
    for kind,src in [('Gloves','ArmorBody'),('Boots','Boots'),('DutyBoots','DutyBoots')]:
        b.context.scene.unit_settings.scale_length=1
        ref,part=read(d/('SKM_Orion'+('' if kind=='DutyBoots' else 'Flight')+src+'.fbx'))
        b.context.view_layer.update()
        world=part.matrix_world.copy()
        part.data.transform(world)
        if kind=='Boots':
            bm=bmesh.new();bm.from_mesh(part.data)
            bmesh.ops.bisect_plane(bm,geom=list(bm.verts)+list(bm.edges)+list(bm.faces),plane_co=(0,0,.254),plane_no=(0,0,1),clear_outer=True,dist=.00001)
            bm.to_mesh(part.data);bm.free()
        if kind=='Gloves':
            bm=bmesh.new();bm.from_mesh(part.data)
            # Cut on the forearm, past the wrist seam, keeping the donor hand and all finger weights.
            def distance(p):
                wrist=V((.5094,-.1622,1.0696))
                axis=V((.1444,-.1762,-.1724)).normalized()
                return (V((abs(p.x),p.y,p.z))-wrist).dot(axis)
            bmesh.ops.delete(bm,geom=[v for v in bm.verts if abs(v.co.x)<.38 or v.co.z<.88 or distance(v.co)<-.065],context='VERTS')
            bm.to_mesh(part.data);bm.free()
        transforms={j:bones[j]@(ref.matrix_world@ref.data.bones[j].matrix_local).inverted() for j in names}
        W=np.zeros((len(part.data.vertices),len(names)),dtype='f')
        for v in part.data.vertices:
            p=V((0,0,0))
            for g in v.groups:
                name=part.vertex_groups[g.group].name
                W[v.index,names.index(name)]=g.weight
                p+=(transforms[name]@v.co)*g.weight
            if kind=='Boots':
                p.y-=.024*max(0,min(1,(p.z-.155)/.083))*max(0,min(1,(p.y-.03)/.055))
            v.co=p*100
        assign(part,tidy(W))
        if kind=='Gloves':tuck_gauntlets(part,rig)
        if kind=='DutyBoots':finish_duty_boot(part,size)
        b.context.scene.unit_settings.scale_length=.01
        export(part,'SKM_'+size+'_'+kind,'FlightGear')
    for o in list(b.data.objects):
        if o!=rig and '_NamePlate' not in o.name and '_Rank' not in o.name and not o.name.endswith(('_Squadron','_NameTape')) and not o.name.startswith(('SKM_Alliance_'+size+'_Flight','SKM_Marakan_'+size+'_Flight','SKM_'+size+'_Gloves','SKM_'+size+'_Boots','SKM_'+size+'_Duty')):
            b.data.objects.remove(o,do_unlink=True)
    for o in b.context.scene.objects:
        if o.name.startswith('SKM_Marakan_') or '_Duty' in o.name or '_Rank' in o.name:
            o.hide_set(True);o.hide_render=True
    rig.matrix_world=Matrix.Identity(4)
    b.context.view_layer.update()
    b.data.orphans_purge(do_recursive=True)
    b.ops.wm.save_as_mainfile(filepath=str(out/(size+'_Rig.blend')),compress=True)
for size in sys.argv[sys.argv.index('--')+1:] or ['Pilot','Zuri']:build(size)
