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

def blouse_trousers(m,size):
    # In centimetres. The hidden hem remains tucked inside the padded boot.
    # Ease the fabric out over the rim, then blend back to the draped calf.
    from math import atan2, sin, cos, exp
    def ease(x):
        t=max(0.,min(1.,x))
        return t*t*(3.-2.*t)
    pilot=size=='Pilot'
    for v in m.data.vertices:
        p=v.co
        z=p.z
        if z<=13 or z>=34:continue
        side=1 if p.x>0 else -1
        front=ease((2.-p.y)/6)
        rim=14.3+1.25*front-(0 if pilot else .34)
        h=z-rim
        t=ease((h+1.25)/4.6)*(1-ease((z-21)/13))
        if not t:continue
        # Follow the ankle axis while allowing the cloth to fall over the heel.
        u=ease((z-15.5)/14)
        cx=(14.15 if pilot else 13.65)+.4*u
        cy=1.65-2.8*u
        dx=abs(p.x)-cx
        dy=p.y-cy
        theta=atan2(dy*.78,dx)
        r=max(.2,(dx*dx+dy*dy*.61)**.5)
        phase=side*.75+theta*3+.15*h
        fold=h-4.9+.85*cos(theta+side)+.38*sin(phase)
        cloth=(.28*sin(phase)+.14*sin(5*theta-.31*h))*exp(-.012*h*h)
        radius=6.23+.035*(z-18)+cloth+.37*exp(-((fold+1.55)/1.75)**2)-.26*exp(-(fold/1.12)**2)
        # Preserve some of the directional detail of the simulated fabric.
        scale=1+t*.90*(radius/r-1)
        p.x=side*(cx+dx*scale)
        p.y=cy+dy*scale
        p.z-=.64*t*exp(-((h-3.1)/2.4)**2)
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
                    # Keep the rim inside the duty boot shaft, clear of the instep.
                    p.z-=.071*min(1,(.45-p.z)/.27)
                    side=1 if p.x>0 else -1
                    t=min(1,max(0,(.295-p.z)/.14))
                    t=t*t*(3-2*t)
                    pilot=size=='Pilot'
                    p.x+=(side*(.141 if pilot else .136)+.55*(p.x-side*(.155 if pilot else .144))-p.x)*t
                    p.y+=(.017+.59*(p.y+.011)-p.y)*t
                if p.z>1.48:
                    p.z=1.48+(p.z-1.48)*.84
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
            if not duty:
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
            blouse_trousers(m,size)
            export(m,'SKM_'+size+'_Duty','Duty')
        else: export(m,'SKM_'+stem,'T_'+stem)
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
        if kind=='DutyBoots':finish_duty_boot(part,size)
        b.context.scene.unit_settings.scale_length=.01
        export(part,'SKM_'+size+'_'+kind,'FlightGear')
    for o in list(b.data.objects):
        if o!=rig and not o.name.startswith(('SKM_Alliance_'+size+'_Flight','SKM_Marakan_'+size+'_Flight','SKM_'+size+'_Gloves','SKM_'+size+'_Boots','SKM_'+size+'_Duty')):
            b.data.objects.remove(o,do_unlink=True)
    for o in b.context.scene.objects:
        if o.name.startswith('SKM_Marakan_') or '_Duty' in o.name:
            o.hide_set(True);o.hide_render=True
    rig.matrix_world=Matrix.Identity(4)
    b.context.view_layer.update()
    b.data.orphans_purge(do_recursive=True)
    b.ops.wm.save_as_mainfile(filepath=str(out/(size+'_Rig.blend')),compress=True)
for size in sys.argv[sys.argv.index('--')+1:] or ['Pilot','Zuri']:build(size)
