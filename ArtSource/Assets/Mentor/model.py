"""CVL-9 Mentor. Metres, +X bow, +Z up. Background only, no render."""
from pathlib import Path
from math import sin, cos, tau
import bpy, bmesh
from mathutils import Vector
import sys
marakan = '--varkesh' in sys.argv
root = Path(__file__).resolve().parent
if marakan:
    root=root.parent/'Varkesh'
    root.mkdir(exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene
scene.unit_settings.system='METRIC'
collection=bpy.data.collections.new('FCL-19 Varkesh' if marakan else 'CVL-9 Mentor')
scene.collection.children.link(collection)
name='SM_Varkesh' if marakan else 'SM_Mentor'
materials=[]
for key,rgb in [('Titanium',(.38,.455,.52)),('FleetBlue',(.035,.135,.28)),
                ('FlightDeck',(.075,.102,.134)),('Machinery',(.025,.045,.075)),
                ('Ivory',(.78,.80,.73)),('Guidance',(.09,.68,1)),('Amber',(1,.39,.058))]:
    if marakan:
        rgb={'Titanium':(.14,.045,.055),'FleetBlue':(.29,.023,.015),'FlightDeck':(.058,.048,.06),
             'Machinery':(.01,.009,.018),'Ivory':(.81,.48,.21),'Guidance':(1,.22,.035),'Amber':(1,.78,.21)}[key]
    mat=bpy.data.materials.new(key)
    mat.diffuse_color=(*rgb,1)
    materials.append(mat)
verts=[];faces=[];ids=[];colliders=[]


def loft(sections,slot):
    # Reflection flips the YZ profile. Keep the port armour outward-facing
    # under Unreal's single-sided materials, including the end caps.
    if not marakan:
        profile=sections[0][1]
        area=sum(y*b-z*a for (y,z),(a,b) in zip(profile,profile[1:]+profile[:1]))
        assert abs(area)>1.e-7 and sections[-1][0]>sections[0][0]
        if area<0:
            sections=[(x,p[::-1]) for x,p in sections]
    start=len(verts)
    n=len(sections[0][1])
    for x,profile in sections:
        verts.extend((x,y,z) for y,z in profile)
    last=start+n*(len(sections)-1)
    faces.extend([tuple(reversed(range(start,start+n))),tuple(range(last,last+n))])
    ids.extend([slot]*2)
    for k in range(len(sections)-1):
        for i in range(n):
            a=start+k*n+i
            b=start+k*n+(i+1)%n
            faces.append((a,b,b+n,a+n))
            ids.append(slot)


def section(y,z,w,h,c):
    a,b=w/2,h/2
    if c:
        return [(y+u,z+v) for u,v in [(-a+c,-b),(a-c,-b),(a,-b+c),(a,b-c),
                                        (a-c,b),(-a+c,b),(-a,b-c),(-a,-b+c)]]
    return [(y-a,z-b),(y+a,z-b),(y+a,z+b),(y-a,z+b)]


def box(x,y,z,l,w,h,slot=0,ch=0,solid=False):
    profile=section(y,z,w,h,ch)
    loft([(x-l/2,profile),(x+l/2,profile)],slot)
    if solid:
        colliders.append((x,y,z,l,w,h))


def ring(x,y,z,length,radius,inner,slot,steps=20):
    for j in range(steps):
        p=[(y+r*cos(tau*k/steps),z+r*sin(tau*k/steps)) for r,k in
           [(inner,j),(radius,j),(radius,j+1),(inner,j+1)]]
        loft([(x,p),(x+length,p)],slot)


# One uninterrupted deck and two outboard load-bearing spars.
box(0,0,-7,880,166,14,2,2,True)
box(0,0,61,850,166,12,0,2,True)
box(0,0,-22,788,154,18,3,5,True)
box(-12,0,70,740,130,8,1,3,True)
for side in [-1,1]:
    def bay(x,y,z,l,w,h,m=0,c=0,solid=False):
        box(x,side*y,z,l,w,h,m,c,solid)
    # Side turnouts, 94 m fore/aft. The roof and aft wall stay outside the swept path.
    for sections in [[(-432,103,25,48,78,8),(-358,116,24,76,102,14),(40,116,24,76,102,14)],
                     [(134,116,24,76,102,14),(228,116,24,76,102,14),(373,105,26,54,84,11),(436,97,26,36,62,7)]]:
        loft([(x,section(side*y,z,w,h,c) if marakan else section(side*94,23,34,73,8)) for x,y,z,w,h,c in sections],0)
    for x,length in [(-193,466),(280,292)]:
        bay(x,79,27.5,length,5,59,3)
        colliders.append((x,side*108,26,length,61,88) if marakan else (x,side*94,23,length,34,73))
    bay(87,108,-7,94,64,14,2,0,True)
    bay(87,108,58,94,64,28,0,0,True)
    bay(87,145,25,94,18,102,0,2,True)
    for x in [63,111]:
        bay(x,104,.04,.65,52,.08,4)
        bay(x,108,43,3,46,1,5)
    bay(87,127,.04,47,1,.08,6)
    for y in range(74,123,6):
        bay(87,y,.045,.7,3,.09,6)
    bay(0,76,52,848,3,5,1)
    if marakan:
        bay(-54,154,25,606,3,27,1,1)
        bay(-54,156,24,602,1,4,4)
        for j in range(15):
            x=-334+j*40
            bay(x,155,24,3,6,54,3,2)
            bay(x,113,75,36,48,2,0,.7)
            bay(x,113,-27,35,47,3,1,1)
            for z in [5,43]:
                bay(x+18,154,z,31,2,6,3)
                for n in range(5):
                    bay(x+6+n*6,155,z,2,1,2,5 if j%3==0 else 0)
    # Protected lane, numbered touchdown zone, inset trusses and cable runs.
    for j in range(28):
        x=-405+30*j
        if not 38<x<136: bay(x,75,27.5,3,4,55,0,.8)
        bay(x,65,52,3,23,6,0,1)
        bay(x,69,48,7,3,1,5)
        if x+22<40 or x+2>134:
            bay(x+12,76,24,20,1.4,25,1)
            bay(x+12,75,13,18,1,1,6)
        bay(x,32,.035,17,.7,.07,4)
        for y in [5,59]:
            bay(x,y,.055,4,.68,.11,5 if -360<x<360 else 6)
        bay(x,65,.045,21,.38,.09,4)
        if x+20<40 or x-8>134: bay(x+6,75,41,28,2,2,3,.7)
        if j in (1,2,7,8,12,13,25,26):
            for y in [14,50]:
                bay(x,y,.04,14,4,.08,4)
    for x in [-422,422]:
        bay(x,74,26,5,4,52,4,.6)
        bay(x,71,26,4,2,46,6,.5)
        bay(x,35,54,6,70,2,3)
        for y in range(5,68,7):
            bay(x,y,52.9,3,3,1,5 if x>0 else 6)
    # Clad the visible end of the arresting deck without intruding above the sill.
    bay(-440.3,39,-7,1.4,76,11,3,1)
    for j in range(6):
        y=7+j*13
        bay(-441.2,y,-7,1.4,11.9,9.6,0,.9)
        bay(-442,y,-8,1,9.2,4.6,2,.6)
        for z in (-9,-7):
            bay(-442.6,y,z,.55,8,.6,3)
        bay(-442,y,-3.8,1,8,1,4)
    for y in (6,32,58):
        bay(-442.7,y,-3.8,.6,4,1.1,5)
    for j in range(5):
        y=8+j*15
        bay(-425.5,y,61,1.6,14,9,3,.9)
        bay(-426.5,y,61,1.4,13,7,0,.6)
        bay(-427.5,y,61,1,9,3,2,.3)
        bay(-428.1,y,61,.5,7,1.1,6 if j in (0,4) else 5)
    # Flush taxi lights and caution studs straddle the retracting blast shields.
    for j in range(22):
        x=112+j*14
        for y in (28,36):
            bay(x,y,.075,2.6,1.2,.08,3)
            bay(x,y,.115,1.8,.7,.008,5)
    for x in (94,108):
        for dy in range(-15,16,3):
            bay(x,32+dy,.08,.65,1.5,.07,6)
    bay(-431,80,26,9,6,65,3,1)
    # Four recessed engines clear of the landing vector.
    for z in [7,44]:
        # Revolved metal throat. Each axial step has a different radial profile.
        def annulus(path,slot,n=32):
            start=len(verts)
            for xx,r in path:
                verts.extend((xx,side*104+r*cos(tau*j/n),z+r*sin(tau*j/n)) for j in range(n))
            for i in range(len(path)):
                a=start+n*i
                b=start+n*((i+1)%len(path))
                for j in range(n):
                    k=(j+1)%n
                    faces.append((a+j,a+k,b+k,b+j))
                    ids.append(slot)
        annulus([(-448,15),(-442,17.6),(-430,17.6),(-430,2),(-438,2),(-441,9),(-448,12)],3)
        annulus([(-449,14.8),(-447,16),(-445,16),(-445,13),(-449,12.4)],0)
        annulus([(-448.8,12.7),(-443,11),(-440,8),(-441,7),(-444,9),(-448.8,11.5)],2)
        annulus([(-446,10.8),(-445,10.6),(-445,9.6),(-446,10)],5)
        annulus([(-442,8.6),(-440,8.1),(-440,3),(-442,3)],5)
        annulus([(-445,2),(-441,4),(-437,4),(-437,.2),(-445,.2)],1)
        for j in range(24):
            # Alternating ceramic petals and heat gaps inside each annular rim.
            def petal(xx,r,R):
                return xx,[(side*104+a*cos(tau*(j+k)/24),z+a*sin(tau*(j+k)/24))
                           for a,k in ((r,.06),(R,.06),(R,.94),(r,.94))]
            loft([petal(-448.9,11.4,12.6),petal(-446.5,10.5,12.1)],4 if j%6==0 else 3)
            loft([petal(-448.5,14.9,15.3),petal(-444,16,17.2)],1 if j%3==0 else 2)
        for y in (83,125):
            bay(-422,y,z,11,4,26,3,.8)
            for h in (-8,0,8):
                bay(-428,y,z+h,2,3,4,0,.5)
        # Inner recovery jamb markers stay visible outside the exhaust discs.
        for h in (-11,-5,1,7,13):
            bay(-434,79,z+h,8,2.5,3,5 if h!=13 else 6,.4)
    for j in range(9):
        bay(-305+j*70,55,72,62,8,9,0,2)
        for k in range(6):
            bay(-325+j*70+k*7,55,76.5,2,6,1,3)
    for x in ([-315,260] if marakan else []):
        bay(x,125,77,46,22,6,1,2)
        bay(x,125,81,30,14,3,3,1)
        for n in range(4):
            bay(x-10+7*n,125,84,3,12,3,0,1)

# Offset tower and raked navigation gallery. Roof panels follow structural bays.
for j in range(12):
    x=-325+j*58
    box(x,0,74.4,53,94,1,0)
    box(x,-18,75,52,5,.35,1)
    box(x,18,75,52,5,.35,1)
    box(x,0,-32,48,96,5,0,2)
    for y in [-35,35]:
        box(x,y,75.4,28,12,1,3)
        for k in range(7):
            box(x-12+k*4,y,76,2,11,1,1)
if marakan:
    for j in range(4):
        box(48+j*6,105,80+j*8,117-j*13,47-j*4,10,1 if j==1 else 0,3,True)
    box(68,105,111,105,47,6,3,2,True)
    box(68,105,116,110,49,5,0,2,True)
    for j in range(17):
        for s in [-1,1]:
            box(21+j*6,105+s*23.5,111,4.8,.45,2.5,5)
    for x,h in [(33,38),(54,22),(95,13)]:
        box(x,105,118+h/2,3,3,h,3,.5,True)
        box(x,105,118+h,2,2,2,6)
        box(x,105,118+h*.75,5,22,2,0)
# High-contrast runway identification, built into the roof plating.
for x,y,l,w in [(296,0,4,24),(316,0,4,24),(336,0,4,24),(306,10,20,4),(306,-10,20,4),(326,10,20,4)]:
    box(x,y,76,l,w,.6,4)

if not marakan:
    # Tapered shoulder armour on independent spars around the flight deck.
    for s in (-1,1):
        for j in range(17):
            x=-398+j*48
            rake=6.3/48
            edge=260.78-j*6.3
            inner=136 if 18<x<157 else 78
            def rib(a,inset,cap):
                outer=edge-rake*(a-x)-inset
                # A continuous raked shoulder and narrow chine, leaving the deck clear.
                h=cap-(outer-inner)*.12
                pts=[(inner,-18),(outer-18,-11),(outer,9),(outer,h-6),
                     (outer-6,h),(inner+10,cap),(inner,cap)]
                return a,[(s*y,z) for y,z in pts]
            loft([rib(x-20,5,67),rib(x-16,0,74),rib(x+14,0,74),rib(x+18,4,67)],0)
            loft([rib(x+16,9,63),rib(x+30,9,63)],3)
            if inner>78:
                # Bridge each shoulder over the turnout without lowering its ceiling.
                loft([(a,section(s*108,55+(cap-55)/2,62,cap-55,1))
                      for a,cap in [(x-20,67),(x-16,74),(x+14,74),(x+18,67)]],0)
                box(x+23,s*108,59,14,62,8,3,1)
            # Follow the exact rib plane at each end so the raised panels are seated.
            def skin(dx,dy,length,width,base,top,mat):
                panels=[]
                for u in (dx-length/2,dx+length/2):
                    span=edge-rake*u-inner
                    pitch=.12*span/(span-16)
                    panels.append((x+u,[(s*(inner+d),74-(d-10)*pitch+v)
                        for d,v in [(dy,base),(dy+width,base),(dy+width,top),(dy,top)]]))
                loft(panels,mat)
            reach=edge-inner
            skin(-1,15,26,reach-30,-1,.38,2)
            skin(-1,16,24,reach-32,.22,.78,0)
            skin(-1,reach-25,24,3,.5,1,1)
            if j%3==0:
                skin(-1,20,17,13,.56,1.1,3)
                skin(-1,21,15,11,.9,1.4,4)
                skin(-1,23,10,7,1.1,1.65,0)
            else:
                skin(-1,21,17,14,.5,1.15,3)
                for n in range(4):
                    skin(-1,22+n*3,15,1.1,.92,1.55,0)
            if reach>105:
                skin(-1,47,24,1,.5,1,3)
                skin(8,52,3,reach-84,.5,1.3,1)
                skin(-6,reach-35,7,2,.55,1.4,6)
            # Paired lateral station-keeping jets. Local X is the nozzle axis.
            if j in (2,5,12,16):
                box(x-1,s*(edge-1),34,28,8,18,3,2)
                for offset in (-7,5):
                    first=len(verts)
                    for start,length,radius,bore,material in [
                            (2,3,5.7,4.1,0),(4.8,1.6,5.3,4.1,1),
                            (3,3.2,4.1,3.2,3),(3.1,.4,3.2,1.9,5)]:
                        ring(start,0,0,length,radius,bore,material,steps=12)
                    for k in range(first,len(verts)):
                        u,v,w=verts[k]
                        verts[k]=(x+offset-s*v,s*(edge+u),34+w)
            # Inset strips follow the same rake as the front edge.
            for band,depth,slot in [(11,1,3),(6,1.4,5)]:
                loft([(a,section(s*(edge-rake*(a-x)),16,depth,4 if slot==3 else 1.7,0))
                      for a in (x-band,x+band)],slot)
            box(x-1,s*82,71,31,17,5,0,1)
            colliders.append((x,s*(edge-5+inner)/2,17,36,edge-5-inner,49))
        # Aft service gallery flanks the recovery aperture. Set into the first rib.
        box(-418,s*186,24,4,119,49,3,7)
        box(-420,s*186,24,2,115,45,0,6)
        for y in (148,183,218):
            box(-421,s*y,23,2,32,34,2,3)
            box(-422,s*y,23,1,30,32,0,3)
            box(-422.6,s*y,13,1,26,6,1,1)
            if y==183:
                box(-423,s*y,27,2,23,16,3,2)
                box(-424,s*y,27,1,20,13,0,1)
                box(-424.5,s*y,27,1,1,13,3)
                box(-424,s*y,37,2,10,1.2,6)
            else:
                box(-423,s*y,27,2,24,17,3,1)
                for n in range(5):
                    box(-424,s*y,21+3*n,2,22,1.2,2,.3)
        for y in (133,236):
            box(-421,s*y,42,2,6,2,6)
        # Exposed thrust frame, segmented engine lips and radiator shutters.
        for z in (7,44):
            box(-431,s*104,z,10,39,36,3,5)
            for n in range(12):
                t=tau*n/12
                box(-447.6,s*104+14*cos(t),z+14*sin(t),2.8,2,2,4,.32)
        for x0 in (-323,-139,189,278):
            box(x0,s*57 if x0<0 else s*40,92,36,19,1.8,3,.5)
            for n in range(7):
                box(x0-15+5*n,s*57 if x0<0 else s*40,93,2.4,17,1.6,0,.4)
        # Long paired dorsal plates with segmented fleet-colour inserts.
        for a,b,y,width in [(-381,-70,57,69),(131,368,40,48)]:
            def plate(offset,z,w,h):
                return [(x,section(s*y,z,span,h,1)) for x,span in
                        [(a+offset,w*.77),(a+offset+16,w),(b-63-offset,w*.89),(b-offset,w*.28)]]
            loft(plate(0,71,width+3,19),0)
            loft(plate(0,83,width,12),4)
            loft(plate(5,90,width-10,3),1)
            for n in range(1,6):
                xx=a+(b-a)*n/7
                box(xx,s*y,91.6,.9,width*.66,.6,3)
            box(a+31,s*y,92,16,width*.36,1,0)
        # Recessed running lights and paired forward sensor booms.
        box(386,s*101,29,84,25,31,3,5)
        box(403,s*101,29,70,20,25,0,4)
        box(425,s*101,29,28,10,13,1,2)
        # Two forward antennae extend beyond the deck on the existing spars.
        # Preserve the original pivot, launch endpoint and clear lane between them.
        def mast(x,r):
            return x,[(s*101+r*cos(tau*i/12),29+r*sin(tau*i/12)) for i in range(12)]
        for mat,stages in [
                (3,[(435,9),(442,9),(447,6)]),
                (0,[(446,6.4),(456,6.4),(460,4.4)]),
                (2,[(459,4.5),(495,3.6)]),
                (0,[(494,3.8),(499,3.8),(502,2.6)]),
                (4,[(501,2.5),(524,1.7)]),
                (5,[(523.9,1.8),(526,1.8),(527,.8)])]:
            loft([mast(xx,r) for xx,r in stages],mat)
        for xx,r,mat in [(444,8.6,1),(452,6.9,4),(464,4.9,0),(479,4.6,0),(492,4.3,1)]:
            loft([mast(xx,r),mast(xx+2,r)],mat)
        colliders.extend([(449,s*101,29,26,13,13),(480,s*101,29,40,8,8),
                          (513,s*101,29,26,4,4)])
    for z,w,l,m in [(79,86,185,0),(85,79,152,4),(91,66,137,1),(94,45,90,0)]:
        box(24,0,z,l,w,7,m,2)
    box(0,0,102,74,44,8,3,3,True)
    box(0,0,108,82,49,6,0,2,True)
    for side in [-1,1]:
        for j in range(11):
            box(-30+j*6,side*22,102,5,.5,2.4,5)
    for x,h in [(-19,17),(-10,12)]:
        box(x,0,110+h/2,2,2,h,3,.3,True)
        box(x,0,110+h,2,2,2,6)
    for n in range(7):
        box(20+n*6,0,98,3,33,1,3)
    for y in (-23,23):
        box(-10,y,98,26,5,1.4,5)

if marakan:
    # Recessed lateral jets in the Marakan shoulder bands.
    # Six-sided plan: flat stern and bow, four facets meeting at the turnouts.
    # Y doubles below. Compute the edge in final metres to avoid a kink at x=-30.
    def station(x):
        return x+max(-30,min(134,x))
    def beam(x):
        t=station(x)
        return 200-abs(t-80)*(49/542 if t<80 else 50/490)
    for side in (-1,1):
        def armour(x,extra):
            b=beam(x)+extra
            profile=[(134,-18),(b-10,-18),(b,12),(b,37),(b-11,68),(134,68)]
            if side<0: profile.reverse()
            return x,[(side*y,25+(z-25)*(.83 if extra==-4 else 1)) for y,z in profile]
        loft([armour(x,-4) for x in (-432,40,436)],3)
        for x in (-370,-260,-150,-40,40,139,253,367):
            loft([armour(x+d,q) for d,q in [(-22,-3),(-17,0),(0,0),(17,0),(22,-3)]],0)
            for z,sz,mat in [(25,17,1),(25,6,3),(25,2,5)]:
                loft([(a,section(side*(beam(a)-.35+(mat-1)*.12),z,1.1,sz,0))
                      for a in (x-12,x,x+12)],mat)
            box(x,side*143,68,28,15,3,1,.6)
            if x in (-260,-150,139,253):
                for dx in (-7,7):
                    begin=len(verts)
                    ring(-1,0,0,3,5,3,3,12)
                    ring(1,0,0,.6,3,1,5,12)
                    for k in range(begin,len(verts)):
                        u,v,w=verts[k]
                        verts[k]=(x+dx-side*v,side*(beam(x+dx)+u),35+w)
        # Subdivide the collision envelope at the widest point.
        for a,b in [(-415,-238),(-238,-80),(-80,40),(40,155),(155,300),(300,396)]:
            width=min(beam(a),beam(b))-138
            colliders.append(((a+b)/2,side*(134+width/2),24,b-a,width,65))
        for j in range(8):
            x=-350+j*90
            loft([(x,section(side*34,87,14,26,4)),(x+85,section(side*34,80,10,10,3))],1)
    verts=[(station(x),2*y,z) for x,y,z in verts]
    colliders=[((station(x-l/2)+station(x+l/2))/2,2*y,z,station(x+l/2)-station(x-l/2),2*w,h) for x,y,z,l,w,h in colliders]

def make(key,vs,fs):
    mesh=bpy.data.meshes.new(key)
    mesh.from_pydata(vs,[],fs)
    mesh.update()
    assert not mesh.validate(),key
    obj=bpy.data.objects.new(key,mesh)
    collection.objects.link(obj)
    return obj


hull=make(name,verts,faces)
for m in materials:
    hull.data.materials.append(m)
for f,i in zip(hull.data.polygons,ids):
    f.material_index=i
# Tiled local metric UVs. No lightmap atlas on this movable ship.
def uv(mesh):
    channel=mesh.uv_layers.new()
    for p in mesh.polygons:
        axis=max(range(3),key=lambda i:abs(p.normal[i]))
        for i in p.loop_indices:
            point=mesh.vertices[mesh.loops[i].vertex_index].co
            channel.data[i].uv=(point[(axis+1)%3]/5,point[(axis+2)%3]/5)
uv(hull.data)
for j,(x,y,z,l,w,h) in enumerate(colliders):
    p=section(y,z,w,h,0)
    vs=[(a,b,c) for a in (x-l/2,x+l/2) for b,c in p]
    obj=make(f'UCX_{name}_{j:02}',vs,[(3,2,1,0),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)])
    obj.display_type='WIRE'
    obj.hide_render=True


def verify():
    # Check every face's entire bounds, including all simple collision hulls.
    for o in bpy.context.scene.objects:
        bm=bmesh.new()
        bm.from_mesh(o.data)
        assert all(e.is_manifold for e in bm.edges),o.name
        assert all(f.calc_area()>1.e-7 for f in bm.faces)
        bm.free()
        for p in o.data.polygons:
            points=[o.matrix_world @ o.data.vertices[i].co for i in p.vertices]
            assert (max(v.z for v in points)<=.12 or min(v.z for v in points)>=47.4 or
                    min(v.y for v in points)>=69 or max(v.y for v in points)<=-69),o.name
            if max(v.z for v in points)>.12 and min(v.z for v in points)<38:
                assert (max(v.x for v in points)<=(84 if marakan else 42) or min(v.x for v in points)>=(264 if marakan else 132) or
                        min(v.y for v in points)>=(266 if marakan else 133) or max(v.y for v in points)<=(-266 if marakan else -133)),o.name
    obj=bpy.data.objects[name]
    # Identify individual capped rib shells by their full vertical section,
    # including after FBX triangulation. Reject a sheet or inverted component.
    bm=bmesh.new()
    bm.from_mesh(obj.data)
    unseen=set(bm.verts)
    ribs=[]
    while unseen:
        part=[unseen.pop()]
        for point in part:
            for edge in point.link_edges:
                other=edge.other_vert(point)
                if other in unseen:
                    unseen.remove(other)
                    part.append(other)
        z=[v.co.z for v in part]
        if abs(min(z)+18)>.02 or abs(max(z)-(68 if marakan else 74))>.02:
            continue
        volume=0.
        for face in {f for v in part for f in v.link_faces}:
            a,*tail=[v.co-part[0].co for v in face.verts]
            volume+=sum(a.dot(b.cross(c))/6 for b,c in zip(tail,tail[1:]))
        assert volume>1000,volume
        ribs.append(volume)
    bm.free()
    assert len(ribs)==(16 if marakan else 34),len(ribs)
    print("SOLID_RIBS",len(ribs),"minimum cubic metres",round(min(ribs)))
    assert abs(obj.dimensions.x-(1053 if marakan else 976))<.05 and len(obj.data.uv_layers)==1
    assert [m.name for m in obj.data.materials]==['Titanium','FleetBlue','FlightDeck','Machinery','Ivory','Guidance','Amber']
    print(name+'_VERIFIED',tuple(obj.dimensions),len(obj.data.loop_triangles),len(bpy.context.scene.objects)-1)
bpy.context.view_layer.update()
verify()
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(root/(name[3:]+'.blend')))
file=str(root/(name+'.fbx'))
bpy.ops.export_scene.fbx(filepath=file,object_types={'MESH'},axis_forward='-Y',axis_up='Z',
    apply_unit_scale=True,apply_scale_options='FBX_SCALE_UNITS',bake_anim=False,mesh_smooth_type='FACE')
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=file,axis_forward='-Y',axis_up='Z')
bpy.context.view_layer.update()
verify()
