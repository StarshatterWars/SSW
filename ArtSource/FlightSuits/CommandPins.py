"""Terellian metal grades based on ArtSource/Ranks/Rank00 through RankA0.
Called by RigUniforms in Blender. Paired shoulder pins and a separate gold breast plate.
"""
import bpy
from math import cos,sin,pi
from mathutils import Vector as V,geometry
from mathutils.bvhtree import BVHTree
from collections import defaultdict

def pins(garment,size,export):
    g=garment.data
    g.calc_loop_triangles()
    tris=[tuple(t.vertices) for t in g.loop_triangles]
    surface=BVHTree.FromPolygons([v.co for v in g.vertices],tris,all_triangles=True)
    for number in range(-2,22):
        red=number>=11 or number==-2
        grade=number-11 if number>=11 else number
        points=[]; faces=[]; skin=[]; colors=[]
        for side in ([0] if grade<0 else [1,-1]):
            def vertex(x,y,h):
                if side:
                    start=V((side*(15.4-y),1.6+side*x,185))
                    direction=V((0,0,-1))
                else:
                    # Top Marakan stud is at 144 cm, Alliance emblem at 138.5.
                    height=(147.4 if red else 144.2)/(1 if size=='Pilot' else 1.033)
                    # Fit the Marakan plate inside the chest facing, clear of the gold piping.
                    center=(5.9 if red else 9.2)/(1 if size=='Pilot' else 1.033)
                    start=V((center+x*(.88 if red else 1),-44,height+y))
                    direction=V((0,1,0))
                hit,_,index,_=surface.ray_cast(start,direction)
                assert hit and (hit.z>140 if side else hit.y<0),start
                tri=[g.vertices[j] for j in tris[index]]
                coeff=geometry.barycentric_transform(hit,*(v.co for v in tri),V((1,0,0)),V((0,1,0)),V((0,0,1)))
                weights=defaultdict(float)
                for v,factor in zip(tri,coeff):
                    for w in v.groups:weights[w.group]+=max(0,factor)*w.weight
                best=sorted(weights.items(),key=lambda t:-t[1])[:8]
                total=sum(w for _,w in best)
                skin.append([(k,w/total) for k,w in best if w>0])
                points.append(hit-direction*h)
                return len(points)-1
            def relief(x,y,outline,metal,z=.045,top=.32):
                rings=[]
                for scale,h in [(1,z),(1,top-.06),(.83,top)]:
                    rings.append([vertex(x+a*scale,y+b*scale,h) for a,b in outline])
                tip=vertex(x,y,top+.065)
                for j in range(len(outline)):
                    k=(j+1)%len(outline)
                    for a,b in zip(rings,rings[1:]):
                        faces.append((a[j],a[k],b[k],b[j]));colors.append(metal)
                    faces.append((rings[-1][j],rings[-1][k],tip));colors.append(metal)
            def rect(x,y,w,h,metal,z=.045,top=.32):
                # Subdivide the longer edges so enamel bands follow the breast.
                relief(x,y,[(-w,-h),(w,-h),(w,0),(w,h),(-w,h),(-w,0)],metal,z,top)
            def star(x,y,r):
                relief(x,y,[(-sin(i*pi/5)*a,cos(i*pi/5)*a) for i,a in enumerate([r,r*.43]*5)],0,.06,.41)
            if grade<0:
                # Bevel the rim and project the front face onto the jacket.
                for i in range(17):
                    for y,h in [(-1,.04),(-1,.21),(-.91,.30),(.91,.30),(1,.21),(1,.04)]:
                        vertex((i-8)*.5,y,h)
                for i in range(16):
                    for j in range(5):
                        a=i*6+j
                        faces.append((a,a+6,a+7,a+1))
                for a in (0,96):
                    for j in range(2):
                        f=(a+j,a+j+1,a+4-j,a+5-j)
                        faces.append(f if a==0 else f[::-1])
                if grade==-2:
                    # Twin swept metal tips at each end of the Marakan plate.
                    for sign in (-1,1):
                        for shift in (0,.52):
                            base=len(points)
                            for x,y in [(0,-.98),(.68,0),(0,.98),(.37,.98),(1.05,0),(.37,-.98)]:
                                for h in (.045,.32):
                                    vertex(sign*(4+shift+x),y,h)
                            for face in [(1,3,9,11),(3,5,7,9)]+[(i,i+1,(i+3)%12,(i+2)%12) for i in range(0,12,2)]:
                                faces.append(tuple(base+j for j in (face[::-1] if sign>0 else face)))
            elif red:
                # Marakan shield, following UI/Marakan/Rank_00 through Rank_10.
                shield=[(0,1.56),(-1.28,1.05),(-1,-.72),(0,-1.52),(1,-.72),(1.28,1.05)]
                relief(0,0,shield,0,.045,.19)
                relief(0,0,[(x*.90,y*.90) for x,y in shield],2,.20,.275)
                if grade<5:
                    if grade==4:
                        relief(0,.83,[(0,.275),(-.34,0),(0,-.275),(.34,0)],0,.31,.43)
                    for row in range(min(grade+1,4)):
                        y=.34*(min(grade,3)*.5-row)-(.16 if grade==4 else 0)
                        for sign in (-1,1):
                            band=[(0,-.04),(.72,-.22),(.72,-.10),(0,.08)]
                            relief(0,y,[(sign*x,b) for x,b in band[::sign]],0,.31,.40)
                else:
                    for sign in (-1,1):
                        for row in range(2+(grade>=8)):
                            leaf=[(.62,-.28),(.95,.06),(.90,-.18),(.62,-.40)]
                            relief(0,.27*row-.46,[(sign*x,y) for x,y in leaf[::sign]],0,.30,.37)
                    def gem(x,y,w,h,color):
                        shape=[(0,h),(-w,0),(0,-h),(w,0)]
                        relief(x,y,shape,0,.32,.42)
                        relief(x,y,[(u*.76,v*.76) for u,v in shape],color,.43,.50)
                    n=(grade-5)%3+1
                    for i in range(n):gem((i-(n-1)*.5)*.5,0,.206,.354,[3,4,5,6,4,7][grade-5])
                    if grade>=8:gem(0,.82,.24,.16,[6,4,5][grade-8])
            elif grade==0:
                for r,metal,z,h in [(1.06,0,.04,.30),(.54,2,.31,.43)]:
                    relief(0,0,[(r*cos(i*pi/12),r*sin(i*pi/12)) for i in range(24)],metal,z,h)
            elif grade<6:
                for x in ([-.55,.55] if grade in (4,5) else [0]):
                    rect(x,0,.42,1.52,0 if grade%2==0 else 1)
                    for y in ([-1.04,-.60] if grade in (3,5) else [-1.04]):
                        rect(x,y,.35,.105,2,.31,.425)
            elif grade==6:
                rect(0,0,.9,1.56,1)
                star(0,-.54,.64)
            elif grade==7:star(0,0,1.5)
            elif grade==8:
                for x in (-1,1):star(x,0,.89)
            else:
                for i in range(grade-6):
                    a=2*pi*i/(grade-6)
                    star(1.07*sin(a),1.07*cos(a),.79)
        name=f'SKM_{size}_Rank{grade:X}' if grade>=0 else f'SKM_{size}_NamePlate' if grade==-1 else f'SKM_Marakan_{size}_NamePlate'
        if red and grade>=0:name=f'SKM_Marakan_{size}_Rank{grade:X}'
        mesh=bpy.data.meshes.new(name)
        mesh.from_pydata(points,[],faces)
        uv=mesh.uv_layers.new()
        for face,metal in zip(mesh.polygons,colors):
            for j,l in enumerate(face.loop_indices):
                a=2*pi*j/len(face.loop_indices)
                uv.data[l].uv=((metal+.5)/(8 if red else 3)+.027*cos(a),.5+.04*sin(a))
        if grade<0:
            for l in mesh.loops:
                if l.vertex_index>=102:
                    uv.data[l.index].uv=(.015,.4)
                    continue
                i,j=divmod(l.vertex_index,6)
                uv.data[l.index].uv=(.012+i*.0193,[.01,.025,.06,.94,.975,.99][j])
        obj=bpy.data.objects.new(name,mesh)
        bpy.context.collection.objects.link(obj)
        groups=[obj.vertex_groups.new(name=v.name) for v in garment.vertex_groups]
        for i,ws in enumerate(skin):
            for k,w in ws:groups[k].add([i],w,'REPLACE')
        mesh.update()
        export(obj,name,'MarakanRank' if red else 'TerellianRank')
