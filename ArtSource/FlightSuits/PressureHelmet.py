"""SSW pressure helmet. Dimensions in cm. Visor and hardware use separate material slots."""
import bpy as b,math,numpy as np
from mathutils import Vector as V,Matrix
from mathutils.bvhtree import BVHTree
from pathlib import Path
from math import pi,sin,cos
qa=Path.cwd()/'Saved/OrionQA/FlightSuits'
out=Path.cwd()/'ArtSource/FlightSuits/Rig'
def make(size):
    b.ops.wm.read_factory_settings(use_empty=True)
    zuri=size=='Zuri'
    z0=168.5 if zuri else 175.
    facefile='SKM_MH_OrionPilot'+('_Zuri' if zuri else '')+'_FaceMesh.fbx'
    b.ops.import_scene.fbx(filepath=str(qa/facefile),use_anim=False)
    face=max([o for o in b.context.selected_objects if o.type=='MESH'],key=lambda m:len(m.data.vertices))
    b.context.view_layer.update()
    skin=BVHTree.FromPolygons([(face.matrix_world@v.co)*100 for v in face.data.vertices],[p.vertices[:] for p in face.data.polygons])
    b.context.scene.unit_settings.scale_length=.01
    mats=[b.data.materials.new(n) for n in ['PressureShell','Faceplate','Seal','Branch','Titanium','Indicator','Callsign','Squadron','Carrier']]
    pieces=[]
    def surface(name,verts,faces,slots):
        m=b.data.meshes.new(name);m.from_pydata(verts,[],faces);m.update()
        o=b.data.objects.new(name,m);b.context.collection.objects.link(o)
        uv=m.uv_layers.new(name='HelmetUV')
        for p in m.polygons:
            axis=max(range(3),key=lambda i:abs(p.normal[i]))
            for l in p.loop_indices:
                pt=m.vertices[m.loops[l].vertex_index].co
                uv.data[l].uv=(.5+pt[(axis+1)%3]/42,.5+(pt[(axis+2)%3]-(z0 if axis==0 else 0))/42)
        for mat in mats:m.materials.append(mat)
        for p,i in zip(m.polygons,slots):p.material_index=i;p.use_smooth=True
        pieces.append(o)
    # Circumference sections, with a narrow nape and additional clearance over the nose.
    rings=[(-14,8.7,11,7.7),(-13.65,9,11.6,8),(-13,9.1,12.8,8.4),(-12.8,9.3,13.1,8.6),(-11,10.2,15.4,9.1),(-10,10.5,16.4,9.5),(-9.65,10.7,16.7,9.6),(-9.3,10.8,16.9,9.7),(-8,11.1,17.4,10.1),(-6,11.4,17.8,10.6),(-3,11.7,18,10.9),(0,11.8,17.8,11),(3,11.75,17.2,10.8),(5,11.6,16.6,10.4),(7.3,11.1,15.6,9.6),(7.7,11.1,15.5,9.5),(8.1,11.2,15.8,9.5),(8.5,11.1,15.7,9.4),(9,10.8,15,9),(9.45,10.7,14.75,8.75),(10.5,10,13.5,8),(11.7,8.9,12,7),(12.8,7.6,10.6,5.9),(13.8,5.7,8.5,4.1),(14.5,3.6,6.3,2.1),(14.9,1.5,3.9,-.4),(15,.15,2.3,-1.9)]
    def pt(r,a,off=0):
        z,w,f,g=r
        # The head rotates inside the pressure collar. Flare the nape over the
        # collar, tapering into the crown without moving the clear faceplate.
        rear=max(0.,min(1.,.72-.77*cos(a)))
        flare=max(0.,min(1.,(-z+1.)/11.))
        g+=rear*flare*5.1
        w+=rear*flare*(1.8 if zuri else 3.1)
        return ((w+off)*sin(a)*(.966 if zuri else 1),(g-f)/2-((f+g)/2+off)*cos(a),z+z0+((4.3 if zuri else 3.9)*min(1,max(0,(-z-7)/7))*min(1,max(0,1.4-1.55*cos(a)))))
    v=[];fs=[];ids=[]
    n=96
    for j,r in enumerate(rings):
        for i in range(n):
            v.append(pt(r,i*2*pi/n))
            if not j:continue
            a=(j-1)*n+i;c=(j-1)*n+(i+1)%n
            fs.append((a,c,c+n,a+n))
            t=min(i,n-1-i)
            visor=8<=j<=14 and t<17
            k=1 if visor else 2 if ((7<=j<=15 and t<18) or j in [1,2,6,16]) else 3 if j in [3,19] or (8<=t<=9 and j>19) else 0
            # Flush, curved paint areas. Rear name and side roundels clear
            # the faceplate and the raised headset hardware.
            if 11<=j<=12 and 39<=i<57:k=6
            if 11<=j<=13 and 30<=t<38:k=7 if i<48 else 8
            ids.append(k)
    fs.append(tuple(range(len(v)-n,len(v))));ids.append(0)
    surface('Shell',v,fs,ids)
    def part(loc,dim,i,rounding=.08,angle=(0,0,0),radial=False):
        if radial:b.ops.mesh.primitive_cylinder_add(vertices=32,radius=1,depth=2)
        else:b.ops.mesh.primitive_cube_add()
        o=b.context.object
        o.scale=V(dim)*.5
        b.ops.object.transform_apply(location=False,rotation=False,scale=True)
        o.rotation_euler=angle;o.location=V(loc)+V((0,0,z0))
        o.data.materials.append(mats[i])
        mod=o.modifiers.new('rolled rim','BEVEL');mod.width=rounding;mod.segments=3
        b.ops.object.modifier_apply(modifier=mod.name)
        pieces.append(o)
    for s in (-1,1):
        x=(11.1 if zuri else 11.5)*s
        for off,r,depth,k in [(0,8.2,.94,2),(.49,7.6,.68,0),(.9,6.9,.35,4),(1.1,6.48,.45,0),(1.35,5.4,.28,3),(1.51,5,.28,0)]:
            part((x+s*off,-2,-1.25),(r,r,depth),k,.085,(0,pi/2,0),True)
        for i in range(6):
            t=i*pi/3
            part((x+s*1.38,-2+2.96*sin(t),-1.25+2.96*cos(t)),(.34,.34,.15),4,.035,(0,pi/2,0),True)
        for j in range(-2,3):
            part((x+s*1.68,-2,-1.25+j*.53),(.17,2.65-.24*abs(j),.22),2,.05)
        part((x*(.90 if zuri else 1.06),-2,-6.55),(1.25,4.5,4.1),0,.32,(.28,0,0))
        part((x*(.95 if zuri else 1.11),-2.4,-6.4),(.43,3.4,1.72),2,.14,(.28,0,0))
        part((x*(.98 if zuri else 1.14),-2.4,-6.4),(.18,2.15,.32),5,.045,(.28,0,0))
        part((x*.85,-8,-9),(1.8,4,2.3),0,.36,(.15,0,-s*.26))
    part((0,-15.5,-11.25),(8.2,2.5,3.05),0,.49,(-.33,0,0))
    part((0,-16.6,-11.22),(6.9,.58,1.96),2,.16,(-.33,0,0))
    for i in range(-4,5):
        part((i*.69,-16.93,-11.14),(.31,.19,1.16),4,.065,(-.33,0,0))
    b.ops.object.select_all(action='DESELECT')
    for o in pieces:o.select_set(True)
    b.context.view_layer.objects.active=pieces[0]
    b.ops.object.join()
    m=b.context.object
    while m.data.uv_layers:m.data.uv_layers.remove(m.data.uv_layers[0])
    uv=m.data.uv_layers.new(name='Hardware')
    for p in m.data.polygons:
        axis=max(range(3),key=lambda i:abs(p.normal[i]))
        for i in p.loop_indices:
            v=m.data.vertices[m.data.loops[i].vertex_index].co-V((0,0,z0))
            if p.material_index>=6:
                row,col=divmod(m.data.loops[i].vertex_index,n)
                left,width,height={6:(39,18,6),7:(30,8,8),8:(58,8,8)}[p.material_index]
                assert left<=col<=left+width and 10<=row<=13
                uv.data[i].uv=((col-left)/width,(v.z+3)/height)
            else:uv.data[i].uv=(.5+v[(axis+1)%3]/46,.5+v[(axis+2)%3]/46)
    m.name='SM_'+size+'_PressureHelmet'
    hits=skin.overlap(BVHTree.FromPolygons([v.co for v in m.data.vertices],[p.vertices[:] for p in m.data.polygons]))
    print('DATA',size,len(hits),len(m.data.vertices),flush=True)
    if hits:
        pts=np.array([m.data.vertices[m.data.polygons[j].vertices[0]].co for i,j in hits])
        print('DATA bounds',pts.min(0),pts.max(0))
    b.ops.export_scene.fbx(filepath=str(out/(m.name+'.fbx')),use_selection=True,object_types={'MESH'},axis_forward='-Y',axis_up='Z',bake_anim=False,mesh_smooth_type='FACE',path_mode='STRIP')
for size in ['Pilot','Zuri']:make(size)
