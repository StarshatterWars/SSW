"""Orion outboard plasma exhausts. Blender metres, ship origin, aft is -X."""
from pathlib import Path
from math import sin,cos,pi
import bpy,bmesh
from mathutils import Vector
root=Path(__file__).resolve().parents[1]/'ArtSource/Assets/Orion'
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(root/'Windows/OrionHullCommandWindows.fbx'))
hull,=bpy.context.scene.objects
rim=[hull.matrix_world@v.co for v in hull.data.vertices if abs((hull.matrix_world@v.co).x+1082.47)<.05]
bpy.data.objects.remove(hull,do_unlink=True)
verts,faces,slots=[],[],[]
def quad(indices,m):
    faces.append(indices)
    slots.append(m)
def lathe(profile,mat,start=0,end=2*pi,n=64):
    # Each point is aft depth from the original rim and radial distance.
    first=len(verts)
    count=len(profile)
    closed=end-start>=2*pi-1e-6
    for j in range(n if closed else n+1):
        a=start+(end-start)*j/n
        for d,r in profile:
            verts.append((-1082.47-d,cy+cos(a)*r,cz+sin(a)*r))
    for j in range(n):
        f=first+j*count
        g=first+((j+1)%n if closed else j+1)*count
        for i in range(count):
            k=(i+1)%count
            quad([f+i,g+i,g+k,f+k],mat)
    if not closed:
        quad(list(range(first,first+count)),mat)
        quad(list(reversed(range(first+n*count,first+(n+1)*count))),mat)
def band(d,e,r,t,m):
    lathe([(d,r),(e,r),(e,r+t),(d,r+t)],m)
for side in (-1,0,1):
    for high in (False,True):
        pts=[p for p in rim if (p.y*side>50 if side else abs(p.y)<20) and (p.z>10)==high]
        assert len(pts)>=30
        cy,cz=[(min(p[i] for p in pts)+max(p[i] for p in pts))/2 for i in (1,2)]
        print('ENGINE',cy,cz)
        # Fixed vanes sit in front of the throttle-controlled emissive face.
        band(.18,.68,12.95,1.38,0)
        band(.26,.85,10.65,.45,1)
        band(.14,.72,7.8,.55,2)
        band(.10,.83,4.6,.62,1)
        band(.20,1.22,.16,2.25,2)
        band(.38,1.05,2.32,.47,1)
        for k in range(18):
            a=k*pi/9
            lathe([(.34,2.4),(.91,2.4),(.84,13.22),(.20,13.22)],1 if k%3==0 else 2,a-.036,a+.036,1)
        if not side: continue
        # Double-wall liner, stepped ceramic throat, rolled lip and cooling rings.
        lathe([(-3,14.6),(.1,14.1),(3,14.85),(5.6,15.8),(5.6,16.4),(1,17.4),(-3,17.5)],0)
        band(-1.7,-.4,17.4,1.15,2)
        band(-.4,.05,17.35,.7,1)
        band(5.4,5.75,15.72,.82,1)
        for j in range(5):
            d=.28+j*.78
            band(d,d+.22,14.02+.265*d,.42,1 if j in (0,4) else 2)
        for j in range(32):
            a=j*pi/16
            # Overlapping insulated petals and bright edge bevels.
            lathe([(.15,17.36),(.55,17.98),(4.85,17.08),(5.45,16.45),(5.1,16.2),(.2,17.1)],2 if j%4 else 1,a+.008,a+.188,3)
            lathe([(.56,17.98),(.74,18.07),(4.64,17.25),(4.85,17.06)],1,a+.082,a+.114,1)
            lathe([(1.25,17.83),(1.32,17.94),(3.78,17.4),(3.85,17.29)],0,a+.027,a+.066,1)
            if j%2==0:
                lathe([(-2.5,18.1),(-2.25,18.9),(.9,18.9),(1.6,18.12),(1.6,17.6),(-2.5,17.4)],2,a+.023,a+.173,2)
                lathe([(.92,18.7),(1.5,18.14),(1.63,18.21),(1.04,18.83)],3,a+.052,a+.144,1)
        # Pipe runs on the inboard side of each paired stern housing.
        for j in range(8):
            a=j*pi/4
            lathe([(-2.6,18.05),(-2.6,18.35),(-1.7,18.35),(-1.7,18.05)],1,a+.05,a+.71,8)
# Two paired service frames. Hull shoes extend into the existing stern
# casting. All detail is batched, without individual tick or physics bodies.
def panel(x,y,z,w,d,h,m):
    first=len(verts)
    for dx in (-1,1):
        for dy in (-1,1):
            for dz in (-1,1):
                verts.append((x+dx*w/2,y+dy*d/2,z+dz*h/2))
    for f in [(0,1,3,2),(4,6,7,5),(0,4,5,1),(2,3,7,6),(0,2,6,4),(1,5,7,3)]:
        quad([first+j for j in f],m)
for side in (-1,1):
    axis=.08+side*71.357
    for rail in (-1,1):
        y=axis+rail*20.8
        panel(-1080.6,y,9.55,7.8,3.7,69,0)
        panel(-1084.4,y,9.55,1.3,2.25,66,1)
        for i in range(11):
            z=-20.45+i*6
            panel(-1085.25,y,z,.9,3.45,5.45,2)
            for j in range(4):
                panel(-1085.88,y,z-1.65+j*1.1,.55,2.7,.47,1)
            if i in (0,5,10):
                panel(-1086.22,y,z,.42,1.55,.45,3)
        for z in (-28.9,48.05):
            panel(-1081.8,axis+rail*10.7,z,6.3,21.8,2.2,2)
            for j in range(6):
                panel(-1085.1,axis+rail*(2.3+3.3*j),z,.69,2.75,1.66,1)
        panel(-1082.3,axis+rail*14,9.55,6.2,12,5,0)
        panel(-1085.5,axis+rail*14,9.55,1.6,10,3.75,2)
        for j in range(5):
            panel(-1086.5,axis+rail*(10+j*2),9.55,.6,1.45,2.9,1)
name='SM_OrionOutboardDrives'
mesh=bpy.data.meshes.new(name)
mesh.from_pydata(verts,[],faces)
for label in ('Ceramic','Titanium','Gunmetal','PilotLight'):
    mesh.materials.append(bpy.data.materials.new(label))
for face,m in zip(mesh.polygons,slots):face.material_index=m
bm=bmesh.new()
bm.from_mesh(mesh)
assert all(e.is_manifold for e in bm.edges)
bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
bm.to_mesh(mesh)
bm.free()
mesh.update()
uv=mesh.uv_layers.new()
for f in mesh.polygons:
    axes=sorted(range(3),key=lambda i:abs(f.normal[i]))[:2]
    for i in f.loop_indices:
        v=mesh.vertices[mesh.loops[i].vertex_index].co
        uv.data[i].uv=tuple(v[k]*.25 for k in axes)
obj=bpy.data.objects.new(name,mesh)
bpy.context.collection.objects.link(obj)
mesh.calc_loop_triangles()
print('TRIANGLES',len(mesh.loop_triangles))
bpy.ops.export_scene.fbx(filepath=str(root/(name+'.fbx')),axis_forward='-Y',axis_up='Z',apply_unit_scale=True,mesh_smooth_type='FACE',add_leaf_bones=False)
