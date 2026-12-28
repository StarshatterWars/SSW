"""Blender 4.1. Generate both strips, apron and taxi guidance in site metres.
The original Base1 and the previous FBX remain available for comparison."""
import bpy, math, json
from mathutils import Vector
from pathlib import Path
root=Path(__file__).resolve().parent
source=(root/'BuildJanekRunway.py').read_text(encoding='utf8')
source=source[:source.index('mesh.normal_update()')]
source=source.replace('deck_z = .0396','deck_z = .04').replace('5.10, 7.0486','-7.0486, -5.10')
exec(compile(source,str(root/'BuildJanekRunway.py'),'exec'))
# Recessed fixtures and paint sit just above the common pavement plane.
for v in mesh.verts:
    if v.co.z>.03: v.co.z=.04
# Connect the diagonal runway to the apron with a level 136 m exit.
# Splay the throat where the controller turns aircraft onto the parallel lane.
add_surface([(x/400,y/400,deck_z) for x,y in
             [(112,-2040),(293,-2040),(293,-445),(112,-445)]],
            ((.619,.323),(.689,.323),(.689,.005),(.619,.005)))
mesh.normal_update()
mesh.to_mesh(runway.data)
mesh.free()
runway.name='SM_JanekFlightLine'
runway.data.materials.clear()
names=['Pavement','WhitePaint','TaxiGold','EdgeWhite','ThresholdGreen','EndRed','TaxiBlue','CautionAmber','PaintBorder']
for name in names: runway.data.materials.append(bpy.data.materials.new(name))
for f in runway.data.polygons:f.material_index=0
verts=[];faces=[];slots=[]
def quad(c,a,b,w,h,mat,z):
    if mat in (1,2):
        # Dark anti-glare border for pale concrete and rain. Keep the outer
        # pavement level and do not project one strip across the other.
        quad(c,a,b,w+.68,h+(.0 if h<=6 and mat==1 else .35),8,16.012)
    i=len(verts)
    for u,v in ((-1,-1),(1,-1),(1,1),(-1,1)):
        p=c+a*(w*.5*u)+b*(h*.5*v)
        verts.append((p.x/400,p.y/400,z/400))
    faces.append(tuple(range(i,i+4)) if a.x*b.y>a.y*b.x else (i,i+3,i+2,i+1))
    slots.append(mat)
def line(a,b,w,m,z=16.034):
    d=b-a
    if d.length<.01:return
    n=d.normalized()
    quad((a+b)*.5,n,Vector((-n.y,n.x)),d.length+.025,w,m,z)
def lamp(p,mat):
    # Low inset lens with bevelled sides for visibility on shallow approaches.
    i=len(verts)
    for r,z in ((.53,16.042),(.34,16.17)):
        for k in range(6):
            t=k*math.pi/3
            verts.append(((p.x+r*math.cos(t))/400,(p.y+r*math.sin(t))/400,z/400))
    for k in range(6):
        j=(k+1)%6
        faces.append((i+k,i+j,i+j+6,i+k+6));slots.append(mat)
    faces.append(tuple(range(i+6,i+12)));slots.append(mat)
def strip(begin,end,ids):
    A,B=Vector(begin),Vector(end)
    L=(B-A).length
    # Break edge stripes and lights across the intersecting pavement.
    # Both strips stop before entering the shared pavement.
    main=ids[0]=='27'
    def junction(p,margin=0):
        return (abs(p.x+p.y+768)/math.sqrt(2) if main else abs(p.x)) <= 112+margin
    for side,number in enumerate(ids):
        origin=A if not side else B
        f=(B-A).normalized()*(1-2*side)
        r=Vector((f.y,-f.x))
        def point(x,y):return origin+r*x+f*y
        def mark(x,y,w,h):
            if main and x>90 and side==0 and y<340: return
            if not junction(point(x,y),math.hypot(w,h)/2+.6):
                quad(point(x,y),r,f,w,h,1,16.023)
        mark(0,0,190,2)
        for sign in (-1,1):
            for i in range(8):mark(sign*(10+10.5*i),38,5,58)
            mark(sign*42,360,14,51)
            for at,count in ((185,3),(550,2),(725,1)):
                for i in range(count):mark(sign*(32+i*6),at,3,28)
            for y in range(0,int(L/2),54):
                p=point(sign*103,y)
                if not junction(p,3) and not (main and sign>0 and side==0 and y<340):
                    lamp(p,7 if y<540 else 3)
            for y in range(0,math.ceil(L/2),6):
                h=min(6,L/2-y)
                mark(sign*96,y+h*.5,1.55,h)
        for x in range(-96,97,8):
            lamp(point(x,-2),4);lamp(point(x,-6),5)
        # Angular stencil numerals, oriented for the approaching aircraft.
        for x,ch in zip((-13,13),number):
            for seg in {'0':'abcdef','1':'bc','2':'abged','3':'abgcd','7':'abc','9':'abcdfg'}[ch]:
                u,v,w,h={'a':(0,19,20,3),'b':(8.5,9.5,3,15),'c':(8.5,-9.5,3,15),
                    'd':(0,-19,20,3),'e':(-8.5,-9.5,3,15),'f':(-8.5,9.5,3,15),'g':(0,0,20,3)}[seg]
                mark(x+u,108+v,w,h)
    f=(B-A).normalized()
    for k in range(0,int(L-300),60):
        if not junction(A+f*(167+k),19):
            line(A+f*(150+k),A+f*(min(L-150,184+k)),2.1,1,16.022)
    for k in range(145,int(L-145),30):
        if not junction(A+f*k,3):lamp(A+f*k,3)
strip((0,-2560),(0,2560),('27','09'))
strip((1224,-1992),(-2764,1996),('31','13'))
def apron(x,y):return Vector((600+x,-2440-y))
def path(heavy,spot):
    # The same tangent arcs as FTaxiLane, including the two original slots.
    h=spot+78
    way=([(-85,-212),(-65,-212),(-65,-140),(-101,-92)] if heavy else
         [(12,-75),(43,-75),(43,-118),(-101,-118)])
    way.extend([(-101,h),(-480,h),(-480,spot)])
    return rounded(way)
def rounded(way):
    points=[apron(*p) for p in way]
    out=[points[0]]
    for a,b,c in zip(points,points[1:],points[2:]):
        d=min(48,.45*min((b-a).length,(b-c).length))
        u,v=b+(a-b).normalized()*d,b+(c-b).normalized()*d
        for j in range(17):
            t=j/16
            out.append(u.lerp(b,t).lerp(b.lerp(v,t),t))
    return out+[points[-1]]
for y in range(-1360,-405,45):
    for x in (-440,-310): lamp(apron(x,y),6)
seen=set()
for heavy in (False,True):
    inbound=[(-576+math.sqrt(2)*68*math.cos(math.pi*(.75+i/32)),
              -1788+math.sqrt(2)*68*math.sin(math.pi*(.75+i/32))) for i in range(33)]
    inbound.extend([(-375,-1723),(-375,-370),(-102,-370)])
    inbound+= [(-102,-212),(-85,-212)] if heavy else [(-102,-118),(12,-118),(12,-75)]
    for route in (rounded(inbound),path(heavy,-40),path(heavy,120)):
        for a,b in zip(route,route[1:]):
            # The painted return guide picks up only on the exit side of both strips.
            if min(a.x,b.x)<114 or max(a.x+a.y,b.x+b.y)>-768-114*math.sqrt(2): continue
            key=tuple(round(z,3) for z in (*a,*b))
            if key in seen:continue
            seen.add(key)
            line(a,b,.82,2)
    y=-212 if heavy else -75
    start=-236 if heavy else -20.75
    end=-85 if heavy else 12
    line(apron(start,y),apron(end,y),.5,2)
    line(apron(end,y-6),apron(end,y+6),.65,2,16.043)
    for k in range(round(start),round(end),9):
        for side in (-1,1):lamp(apron(k,y+side*(41 if heavy else 9.8)),6)
for y in (38,198):
    for x in range(-390,-110,22):
        for side in (-1,1):lamp(apron(x,y+side*45),6)
# Both original slots face apron -Y. Leave 70 m from each centre to the
# stop bar, solid pair towards the pilot, dashed pair on the runway side.
for y in (-110,50):
    quad(apron(-480,y-.75),Vector((1,0)),Vector((0,1)),87,8,8,16.028)
    for off in (0,1.7,-1.7,-3.4):
        for k in range(-42,42,3):
            if off>=0 or k%6==0:line(apron(-480+k,y+off),apron(-477+k,y+off),.86,2,16.045)
    for x in (-524,-436):lamp(apron(x,y),7)
# Check convex face extents, including anti-glare borders, against the two
# strip half-planes. No paint or lens may intrude into their common pavement.
for face,slot in zip(faces,slots):
    xy=[(verts[i][0]*400,verts[i][1]*400) for i in face]
    assert (all(x>112 for x,y in xy) or all(x<-112 for x,y in xy)
            or all(x+y+768>112*math.sqrt(2) for x,y in xy)
            or all(x+y+768<-112*math.sqrt(2) for x,y in xy)),(slot,xy)
print("Junction clear:",len(faces),"faces checked")
# Retain the donor pivot. Blender local units are 400 site metres.
import bmesh
bm=bmesh.new()
bm.from_mesh(runway.data)
uv=bm.loops.layers.uv.verify()
vs=[bm.verts.new(v) for v in verts]
for ids,slot in zip(faces,slots):
    face=bm.faces.new([vs[k] for k in ids]);face.material_index=slot
    for loop in face.loops:loop[uv].uv=loop.vert.co.xy
bm.normal_update()
bm.to_mesh(runway.data);bm.free()
runway.data.update()
assert all(f.normal.z>.9 for f in runway.data.polygons if f.material_index in (1,2))
bpy.ops.object.select_all(action='DESELECT')
runway.select_set(True)
bpy.context.view_layer.objects.active=runway
bpy.ops.wm.save_as_mainfile(filepath=str(root/'JanekFlightLine.blend'))
bpy.ops.export_scene.fbx(filepath=str(root/'SM_JanekFlightLine.fbx'),use_selection=True,add_leaf_bones=False,bake_anim=False,mesh_smooth_type='FACE')
print('Janek surfaces',len(runway.data.polygons),'height',deck_z*400, 'slots',names)
