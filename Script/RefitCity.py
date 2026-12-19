"""Blender 4.1. Build near city meshes from SSW's archived FBX, in source units."""
import bpy, bmesh
from pathlib import Path
from mathutils import Vector
root=Path(__file__).resolve().parents[1]
src=root/'ArtSource/Assets/Buildings'
out=src/'Refit'
out.mkdir(exist_ok=True)
qa=root/'Saved/CityQA'
qa.mkdir(exist_ok=True,parents=True)
# Pixel regions of CITY_D mapped to each trim, deliberately shared between lots.
atlas={'steel':(201,53,277,81),'glass':(4,7,92,26),'grill':(103,31,138,64),
       'fan':(198,101,236,140),'cap':(103,104,184,184),'trim':(8,136,22,157)}
def detail(o,kind):
    bm=bmesh.new()
    bm.from_mesh(o.data)
    uv=bm.loops.layers.uv.active
    assert uv
    lots=0
    def face(verts,t):
        f=bm.faces.new(verts)
        f.material_index=0
        x,y,u,v=atlas[t]
        for l,(i,j) in zip(f.loops,[(x,v),(u,v),(u,y),(x,y)]):
            l[uv].uv=(i/384,1-j/384)
    def join(first,second,t):
        for k in range(4):
            face((first[k-1],first[k],second[k],second[k-1]),t)
    walls=0
    for f in list(bm.faces):
        if len(f.verts)!=4 or abs(f.normal.z)>.001 or f.material_index!=0: continue
        pts=[v.co.copy() for v in f.verts]
        if max(p.z for p in pts)<.18: continue
        # The four original corners stay fixed. Recess the lit facade behind
        # two vertical pilasters, a sloped sill and a projecting lintel.
        start=next((j for j in range(4) if abs(pts[j].z-pts[(j+1)%4].z)<.001 and pts[j].z<pts[(j+3)%4].z),None)
        if start is None: continue
        edges=list(f.loops)
        edges=edges[start:]+edges[:start]
        frame=[l.vert for l in edges]
        a,b,c,d=[v.co.copy() for v in frame]
        w=(b-a).length
        h=d.z-a.z
        if min(h,w)<.19 or (a+c-b-d).length>.001 or (d-a).xy.length>.001: continue
        tex=[l[uv].uv.copy() for l in edges]
        n=f.normal.copy()
        bm.faces.remove(f)
        def inset(px,py,depth):
            return [bm.verts.new(a+(b-a)*i+(d-a)*j-n*depth)
                    for i,j in ((px,py),(1-px,py),(1-px,1-py),(px,1-py))]
        scale=min(w,h)
        trim=inset(.048*scale/w,.078*scale/h,0.)
        glass=inset(.068*scale/w,.10*scale/h,.043*scale)
        join(frame,trim,'steel')
        join(trim,glass,'trim')
        window=bm.faces.new(glass)
        for l,coord in zip(window.loops,tex):l[uv].uv=coord
        walls+=1
    print('CITY walls',walls)
    bm.normal_update()
    for f in list(bm.faces):
        if f.normal.z<.999 or len(f.verts)!=4 or f.calc_center_median().z<.14: continue
        a,b,c,d=[v.co.copy() for v in f.verts]
        x=b-a
        y=d-a
        if (c-b-y).length>.0001 or abs(x.normalized().dot(y.normalized()))>.001: continue
        w,h=x.length,y.length
        if min(w,h)<.18: continue
        lots+=1
        s=min(w,h)
        height=a.z
        pattern=(kind+lots*7+int(abs(a.x)*79))%4
        def loop(cx,cy,sx,sy,z):
            assert sx>0 and sy>0 and abs(cx-.5)+sx*.5<=.5001 and abs(cy-.5)+sy*.5<=.5001
            return [bm.verts.new(a+x*(cx+i*sx*.5)+y*(cy+j*sy*.5)+Vector((0,0,z*s)))
                    for i,j in ((-1,-1),(1,-1),(1,1),(-1,1))]
        def block(cx,cy,sx,sy,z,dz,wall,top,bevel=.88):
            low=loop(cx,cy,sx,sy,z)
            mid=loop(cx,cy,sx,sy,z+dz*.84)
            high=loop(cx,cy,sx*bevel,sy*bevel,z+dz)
            join(low,mid,wall)
            join(mid,high,'steel')
            face(high,top)
            face(list(reversed(low)),'steel')
        # Continue the facade through a parapet with a recessed mechanical well.
        rim=list(f.verts)
        bm.faces.remove(f)
        for scale,z,t in ((1,.025,'trim'),(.97,.042,'steel'),(.91,.042,'cap'),(.91,.012,'grill')):
            edge=loop(.5,.5,scale,scale,z)
            join(rim,edge,t)
            rim=edge
        face(rim,'cap')
        if pattern==0:
            block(.5,.5,.73,.67,.012,.12,'glass','steel')
            block(.5,.5,.44,.44,.132,.065,'trim','fan')
        elif pattern==1:
            for j in (.29,.71):block(j,.44,.34,.59,.012,.064,'trim','grill')
            block(.5,.81,.75,.08,.012,.038,'steel','steel')
        elif pattern==2:
            block(.34,.5,.41,.69,.012,.22,'glass','cap')
            block(.34,.5,.28,.36,.232,.077,'trim','fan')
            block(.72,.5,.22,.69,.012,.07,'grill','steel')
        else:
            block(.5,.5,.71,.71,.012,.072,'steel','cap')
            for i in (.34,.66):block(i,.5,.255,.44,.084,.035,'grill','fan')
        if height>1.25 and pattern in (0,3):
            block(.12,.12,.085,.085,.012,.13,'steel','trim')
            block(.12,.12,.024,.024,.142,.36,'trim','steel')
    assert lots>0 and all(f.calc_area()>1e-10 for f in bm.faces if f.is_valid)
    bm.normal_update()
    bm.to_mesh(o.data)
    bm.free()
    o.data.update()
    print('CITY',kind,'roofs',lots,'triangles',sum(len(p.vertices)-2 for p in o.data.polygons))

def preview(o,name,angle):
    scene=bpy.context.scene
    scene.render.engine='CYCLES'
    scene.cycles.device='CPU'
    scene.cycles.samples=3
    scene.cycles.max_bounces=1
    scene.render.resolution_x=720
    scene.render.resolution_y=440
    scene.render.resolution_percentage=100
    scene.world=bpy.data.worlds.new('Sky')
    scene.world.color=(.43,.5,.6)
    for m in o.data.materials:
        m.use_nodes=True
        nodes=m.node_tree.nodes
        sh=nodes.get('Principled BSDF')
        tex=nodes.new('ShaderNodeTexImage')
        tex.image=bpy.data.images.load(str(src/'CITY_D.jpg'),check_existing=True)
        m.node_tree.links.new(tex.outputs[0],sh.inputs['Base Color'])
        sh.inputs['Roughness'].default_value=.58
    bpy.ops.object.light_add(type='SUN',location=(2,3,5))
    sun=bpy.context.object
    sun.data.energy=3.3
    sun.rotation_euler=(.65,-.5,-.35)
    bpy.ops.object.camera_add()
    cam=bpy.context.object
    scene.camera=cam
    cam.data.type='ORTHO'
    cam.data.clip_start=.005
    corners=[o.matrix_world@Vector(b) for b in o.bound_box]
    centre=sum(corners,Vector())/8
    cam.location=centre+angle*30
    cam.rotation_euler=(-angle).to_track_quat('-Z','Y').to_euler()
    bpy.context.view_layer.update()
    coords=[cam.matrix_world.inverted()@p for p in corners]
    cam.data.ortho_scale=2.02*max(max(abs(v.x),abs(v.y)*720/440) for v in coords)
    scene.render.filepath=str(qa/(name+'.png'))
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam,do_unlink=True)
    bpy.data.objects.remove(sun,do_unlink=True)
for kind in range(3):
    stem='City0'+str(kind)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(src/'FBX'/(stem+'.fbx')),use_image_search=False)
    o,=bpy.context.scene.objects
    before=o.dimensions.copy()
    slots=[m.name for m in o.data.materials]
    if kind==0:preview(o,stem+'Old',Vector((.46,-1,.43)))
    detail(o,kind)
    bpy.context.view_layer.update()
    assert not o.data.validate()
    outname='SM_'+stem+'_Refit'
    o.name=outname
    bpy.ops.object.select_all(action='DESELECT')
    o.select_set(True)
    bpy.context.view_layer.objects.active=o
    path=out/(outname+'.fbx')
    bpy.ops.export_scene.fbx(filepath=str(path),use_selection=True,object_types={'MESH'},mesh_smooth_type='FACE',use_triangles=True,add_leaf_bones=False,bake_anim=False,path_mode='STRIP')
    preview(o,stem+'Near',Vector((.46,-1,.43)))
    preview(o,stem+'Reverse',Vector((-.42,1,.69)))
    bpy.ops.wm.save_as_mainfile(filepath=str(qa/(stem+'.blend')))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(path),use_image_search=False)
    m,=bpy.context.scene.objects
    assert max(abs(m.dimensions[i]-before[i]) for i in [0,1])<.0001 and m.location.length<.0001
    assert [s.name for s in m.data.materials]==slots and m.data.uv_layers.active
    print('ROUNDTRIP',stem,before[:],m.dimensions[:],slots)
