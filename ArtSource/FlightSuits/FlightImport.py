"""Build millimetre Y-up garment imports with a sewn neck seal and cuff bindings.
Run with Python 3, NumPy, OpenCV and Shapely from the SSW root.
"""
from pathlib import Path
import numpy as np
import cv2
from shapely import Polygon, union_all

ROOT=Path(__file__).resolve().parent
N=3072
FACTIONS={'Alliance':('SquadronIcons/Terellian-Alliance-Patch.png',
    ['354e69','162333','1b3557','366796','92e8ff','abbccc']),
    'Marakan':('UI/Factions/T_MarakanLogo.png',
    ['413738','211d24','5a261f','a93620','ff8832','d3a47b'])}

def make_form(size):
    # Extend the cropped MetaHuman body with a smooth fitting last at the neck.
    qa=ROOT.parents[1]/'Saved/OrionQA/FlightSuits'
    src=(qa/f'{size}_Avatar_mm.obj').read_text()
    offset=sum(l.startswith('v ') for l in src.splitlines())+1
    with (qa/f'{size}_Form_mm.obj').open('w') as dst:
        dst.write(src+'\n')
        y0=1540 if size=='Pilot' else 1493
        for j,(dy,r) in enumerate([(-80,108),(-49,139),(-22,124),(0,93),(24,69),(50,61),(100,60)]):
            for k in range(48):
                a=k*np.pi/24
                print('v',r*np.sin(a),y0+dy,-14+r*.88*np.cos(a),file=dst)
            if j:
                for k in range(48):
                    a=offset+48*(j-1)+k
                    b=offset+48*(j-1)+(k+1)%48
                    print('f',a,b,b+48,a+48,file=dst)

def prepare(size):
    vs=[];uv=[];faces=[]
    for line in (ROOT/f'{size}_Shell_mm.obj').read_text().splitlines():
        if line.startswith('v '): vs.append(list(map(float,line.split()[1:])))
        if line.startswith('vt '): uv.append(list(map(float,line.split()[1:])))
        if line.startswith('f '):
            faces.append([[int(i)-1 for i in s.split('/')[:2]] for s in line.split()[1:]])
    assert len(vs)==1985 and len(faces)==1920
    v=np.array(vs)
    # Mark the four open rims before adding the pressure bindings.
    borders={}
    for start in (593,1001,1289,1697):
        for k in range(24):
            borders[start+k]=(start,k)
    # Split the lower edge segments to form three concentric raised lips.
    out=[]
    for f in faces:
        if f[0][0] not in borders:
            out.append(f)
            continue
        start,k=borders[f[0][0]]
        assert f[3][0]==start+k+24
        center=v[start:start+24].mean(axis=0)
        ends=[f[:2]]
        for t,r in ((.13,1.05),(.27,1.05),(.34,1.01),(.68,1.01),(.76,1.06),(.91,1.06)):
            pair=[]
            for (i,a),(j,b) in zip(f[:2],f[3:1:-1]):
                key=(i,t)
                if key not in borders:
                    borders[key]=len(vs)
                    vs.append((1-t)*v[i]+t*v[j]+(v[i]-center)*(r-1))
                key=('uv',a,b,t)
                if key not in borders:
                    borders[key]=len(uv)
                    uv.append((1-t)*np.array(uv[a])+t*np.array(uv[b]))
                pair.append([borders[i,t],borders[key]])
            ends.append(pair)
        ends.append(f[3:1:-1])
        out.extend(a+b[::-1] for a,b in zip(ends,ends[1:]))
    faces=out
    # Four collar panels share the neckline. Positive Z is forward in the OBJ.
    uv=(np.array(uv)*.92+.005).tolist()
    neck=v[550:590]
    neck[:,1]=(1577 if size=='Pilot' else 1527)-9*np.cos(np.arange(40)*np.pi/20)
    vs[550:590]=neck.tolist()
    rim=list(range(550,590))
    top=1646 if size=='Pilot' else 1596
    base_uv=len(uv)
    for row,(t,r) in enumerate(((0,1),(.29,.89),(.6,.83),(.73,.87),(.88,.87),(1,.82))):
        ids=[]
        for k in range(41):
            i=k%40
            if k==0:
                for part in range(4):
                    for m in range(11):
                        uv.append([.03+part*.069+m*(.00615-.00065*t)+.00325*t,
                                   .942+t*.027+.002*((m-5)/5)**2])
            if k==40: continue
            a=i*np.pi/20
            if row==0: ids.append(rim[i])
            else:
                ids.append(len(vs))
                vs.append([r*(109 if size=='Pilot' else 101)*np.sin(a),
                    neck[i,1]*(1-t)+t*top,-17+r*93*np.cos(a)])
        if row:
            assert np.max(np.linalg.norm(np.asarray(vs)[ids]-np.asarray(vs)[rim],axis=1))<45
            for i in range(40):
                j=(i+1)%40
                u=base_uv+(row-1)*44+i+i//10
                faces.append([[rim[i],u],[rim[j],u+1],[ids[j],u+45],[ids[i],u+44]])
        rim=ids
    v=np.array(vs); uv=np.array(uv); f=np.array(faces)
    pieces=[Polygon(uv[q]) for q in f[:,:,1]]
    islands=union_all(pieces)
    assert len(islands.geoms)==15 and abs(sum(p.area for p in pieces)-islands.area)<1e-7
    return v,uv,f

def trouser_seam(x,h,z,key,size):
    # Measured outboard seam centres on the two millimetre shell patterns.
    line=.036*h+(1 if size=='Pilot' else -2)
    outside=(abs(x)>155)&(key>0)&(h>135)&(h<(962 if size=='Pilot' else 931))
    return outside,z-line

AUXILIARY={'Dantari':('UI/Factions/T_DantariLogo.png',['5f5142','211a14','826032','ac782c','eec052','ffe2ac']),
           'Pirate':('FlightSuits/Insignia/Brotherhood.png',['373e47','12151a','5b3b31','692925','bc5036','afada2'])}

def bake(v,uv,faces,size,factions=FACTIONS):
    # Rasterize object positions on the garment's UVs for continuous markings.
    xyz=np.zeros((N,N,4),np.float32)
    for face in faces:
        pos=v[face[:,0]]
        q=uv[face[:,1]]*[N,-N]+[-.5,N-.5]
        for tri in ([0,1,2],[2,3,0]):
            p=q[tri]
            x,y=np.floor(p.min(axis=0)).astype(int)
            X,Y=np.ceil(p.max(axis=0)).astype(int)+1
            dx,dy=np.meshgrid(np.arange(x,X),np.arange(y,Y))
            u,w=(np.stack([dx,dy],-1)-p[0]).dot(np.linalg.inv(p[1:]-p[0])).transpose(2,0,1)
            inside=(u>=0)&(w>=0)&(u+w<=1)
            xyz[y:Y,x:X,:3][inside]=np.stack([1-u-w,u,w],-1)[inside]@pos[tri]
            xyz[y:Y,x:X,3][inside]=face[0,0]+1
    for faction,(badge,colors) in factions.items():
        image=np.zeros((N,N,3),np.uint8)
        emblem=cv2.imread(str(ROOT.parent/badge),cv2.IMREAD_UNCHANGED)
        palette=np.array([list(bytes.fromhex(c))[::-1] for c in colors],np.uint8)
        for y in range(0,N,128):
            target=image[y:y+128]
            data=xyz[y:y+128]
            valid=data[:,:,3]>0
            x,h,z,key=data[valid].T
            a=abs(x)
            H=h*(1 if size=='Pilot' else 1.033)
            X=a*(1 if size=='Pilot' else 1.082)
            arm=((key>1001)&(key<=1289))|((key>1697)&(key<=1985))
            trunk=(key<=590)&(H<1555)
            leg=(key>590)&(key<=1985)&~arm
            color=np.zeros(len(x),np.int32)
            def paint(mask,k): color[mask]=k
            # Upper yoke, zip, double shoulder webbing and chest markings.
            yoke=H-1390-X*(.20 if faction=='Alliance' else -.34)
            paint(trunk&(yoke>0),3)
            paint(trunk&(abs(yoke)<6),5)
            paint(trunk&(z>0)&(X<13),1)
            paint(trunk&(z>0)&(X<2.8),5)
            paint(trunk&(abs(X-114)<21),1)
            paint(trunk&(abs(X-114)<12),2)
            paint(trunk&(abs(X-114)<19)&(abs(H-1330)<12),5)
            paint(trunk&(X>30)&(X<92)&(abs(H-1351)<4),4)
            paint(trunk&(H<1010),1)
            paint(trunk&(abs(H-987)<4),3)
            buckle=trunk&(z>0)&(abs(H-981)<24)&(X<39)
            paint(buckle,5)
            paint(buckle&(X<32)&(abs(H-981)<18),2)
            paint(buckle&(X<16)&(abs(H-981)<6),4)
            paint(trunk&(abs(X-132)<2),5)
            paint(trunk&(z>0)&(abs(X-114)<13)&(abs(H-1330)<6),1)
            if faction=='Marakan':
                paint(trunk&(z>0)&(X<91)&(abs(H-1374-X*.94)<6),4)
            # Flight sleeve, compression bellows and section braid.
            axial=(X-305)*.6-(H-1325)*.8
            paint(arm&(axial< -48),3)
            paint(arm&(abs(axial+46)<5),5)
            paint(arm&(x<0)&(abs(axial)<32)&((axial+32)%21<8),4)
            paint(arm&(abs(axial-117)<39),1)
            paint(arm&(abs(axial-117)<39)&(axial%17<5),2)
            # The four cuffs use the actual sloped wrist and ankle planes.
            cuff=np.full(len(x),999.,np.float32)
            for start in (593,1001,1289,1697):
                center=v[start:start+24].mean(0)
                normal=np.cross(v[start+6]-center,v[start+12]-center)
                normal/=np.linalg.norm(normal)
                local=(x-center[0])*normal[0]+(h-center[1])*normal[1]+(z-center[2])*normal[2]
                mask=(x*center[0]>0)&(abs(h-center[1])<132)
                cuff[mask]=abs(local[mask])
            collar=((H>=1555)&(a<155))|(key>2561)
            paint(collar|(cuff<66),1)
            paint((cuff<33)&(cuff>4),2)
            paint((abs(cuff-27)<4)|(abs(cuff-55)<3),4)
            paint((abs(cuff-8)<3),5)
            top=1646 if size=='Pilot' else 1596
            paint(abs(h-top+14)<6,5)
            paint(abs(h-top+29)<4,4)
            paint(collar&(z>0)&(a<12),2)
            outside,offset=trouser_seam(x,h,z,key,size)
            paint(outside&(abs(offset)<14),1)
            paint(outside&(abs(offset)<9),3)
            if faction=='Alliance':
                # Dark pressure suit with a continuous slate yoke and clasp.
                palette[0]=[117,65,32]
                palette[3]=[151,139,133]
                color.fill(0)
                paint(trunk&(z>0)&((H>1270+.52*X)|((X<39)&(z>0)&(H>990))),3)
                paint(collar|(arm&((axial< -61)|(cuff<64))),3)
                paint(trunk&(z>0)&(X<8),1)
                paint(trunk&(z>0)&(X>63)&(X<165)&(abs(H-1230-.5*X)<5),1)
                paint(trunk&(abs(H-992)<39),3)
                paint(trunk&(z>0)&(X<33)&(abs(H-992)<24),1)
                paint(trunk&(z>0)&(X<23)&(abs(H-992)<15),5)
            pix=palette[color]
            # Match the center of the skinned patch in RigUniforms.flight_patch (cm to mm).
            cx,cy=(92.5,1410) if size=='Pilot' else (85,1360)
            label=trunk&(z>0)&(abs(x-cx)<44)&(abs(h-cy)<13)
            pix[label]=[22,20,18]
            # Map the patch to the outboard face of the left deltoid.
            radial=(X-305)*.8+(H-1325)*.6
            u=.5-((z+16)*.88-radial*.475)/112
            w=.5+(axial+13)/118
            patch=arm&(x>0)&(radial*.88+(z+16)*.475>25)&((u-.5)**2+(w-.5)**2<.25)
            logo=emblem[(w[patch]*emblem.shape[0]).astype(int),(u[patch]*emblem.shape[1]).astype(int)]
            alpha=logo[:,3:]/255.
            pix[patch]=logo[:,:3]*alpha+palette[5]*(1-alpha)
            target[valid]=pix
        # Edge padding for mip sampling.
        for _ in range(4):
            blank=image.max(2)==0
            image[blank]=cv2.dilate(image,np.ones((3,3),np.uint8))[blank]
        name=f'{faction}_{size}_Flight'
        assert cv2.imwrite(str(ROOT/(name+'.png')),image)
        if faction in AUXILIARY:continue
        (ROOT/(name+'.mtl')).write_text(f'newmtl {name}\nKd 1 1 1\nKs 0.08 0.08 0.08\nmap_Kd {name}.png\n')
        with (ROOT/(name+'.obj')).open('w') as dst:
            print(f'mtllib {name}.mtl\no {name}',file=dst)
            np.savetxt(dst,v,fmt='v %.6f %.6f %.6f')
            np.savetxt(dst,uv,fmt='vt %.8f %.8f')
            print('usemtl',name,file=dst)
            np.savetxt(dst,faces.reshape(-1,8)+1,fmt='f %d/%d %d/%d %d/%d %d/%d')

if __name__=='__main__':
    cv2.setNumThreads(2)
    for size in ('Pilot','Zuri'):
        make_form(size)
        bake(*prepare(size),size)
