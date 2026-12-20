"""Produce padded uniform maps. ORM is linear AO/roughness/metal, normals are DirectX."""
from Uniforms import *
from pathlib import Path
import subprocess
qa=ROOT.parents[1]/'Saved/OrionQA'
pbr=ROOT/'PBR'
pbr.mkdir(exist_ok=True)
sd=Path('C:/Program Files/Adobe/Adobe Substance 3D Designer')
def fabric():
    packages=sd/'resources/packages'
    subprocess.run([sd/'sbscooker.exe','--alias','sbs://'+packages.as_posix(),'--output-path',qa,packages/'materials/pbr/fabric_009.sbs'],check=True)
    subprocess.run([sd/'sbsrender.exe','render',qa/'fabric_009.sbsar','--engine','sse2','--cpu-count','2','--set-value','$outputsize@9,9','--output-name','Weave_{outputNodeName}','--output-path',qa],check=True,stdout=subprocess.DEVNULL)
def write(name,img):
    assert cv2.imwrite(str(pbr/(name+'.png')),np.clip(img,0,255).astype('uint8'),[cv2.IMWRITE_PNG_COMPRESSION,2])
def pad(a,mask):
    border=cv2.dilate(mask.astype('uint8'),np.ones((13,13),'uint8')).astype(bool)&~mask
    # Expand the nearest texels, keeping dark stitches dark.
    _,labels=cv2.distanceTransformWithLabels((~mask).astype('uint8'),cv2.DIST_L2,5,labelType=cv2.DIST_LABEL_PIXEL)
    a[border]=a[mask][labels[border]-1]
    return a
def noise(n,s):
    return cv2.resize(rng.standard_normal((s,s),dtype='f'),(n,n),interpolation=cv2.INTER_CUBIC)
rng=np.random.default_rng(731)
def maps(key,H,R,M,valid):
    H=pad(H,valid)
    smooth=cv2.GaussianBlur(H,(5,5),.87)
    dX=cv2.Sobel(smooth,cv2.CV_32F,1,0,ksize=3)*(-.125)
    dY=cv2.Sobel(smooth,cv2.CV_32F,0,1,ksize=3)*(-.125)
    norm=np.stack([np.ones_like(H),dY,dX],2)
    norm/=np.linalg.norm(norm,axis=2,keepdims=True)
    write(key+'_N',127.5+127.5*norm)
    occ=1-np.clip((cv2.GaussianBlur(smooth,(13,13),3)-smooth)*.25,0,.29)
    write(key+'_ORM',255*pad(np.stack([M,np.clip(R,.25,.94),occ],2),valid))
def gear(kind):
    data=np.load(qa/('Pilot'+kind+'.npz'))
    n=2048
    coords=np.zeros((n,n,4),'f')
    for pos,uv in zip(data['pos'],data['uv']):
        q=uv*[n,-n]+[-.5,n-.5]
        x,y=np.maximum(0,np.floor(q.min(0)).astype(int))
        X,Y=np.minimum(n,np.ceil(q.max(0)).astype(int)+1)
        if X<=x or Y<=y or abs(np.linalg.det(q[1:]-q[0]))<1.e-5:continue
        dx,dy=np.meshgrid(np.arange(x,X),np.arange(y,Y))
        u,v=(np.stack([dx,dy],-1)-q[0]).dot(np.linalg.inv(q[1:]-q[0])).transpose(2,0,1)
        pick=(u>=0)&(v>=0)&(u+v<=1)
        coords[y:Y,x:X,:3][pick]=np.stack([1-u-v,u,v],-1)[pick]@pos
        coords[y:Y,x:X,3][pick]=1
    valid=coords[:,:,3]>0
    x,y,z=coords[:,:,:3].transpose(2,0,1)
    grain=noise(n,n//2)
    H=.17*grain+.052*noise(n,215)
    R=.54+grain*.052;M=np.zeros_like(x)
    c=np.empty((n,n,3),'f');c[:]=rgb('303337')
    if kind!='Gloves':
        toe=y+.16*abs(abs(x)-16)
        sole=z<2.1
        cap=(toe< -16)|(y>5.4)
        c[cap]=rgb('25272a');R[cap]=.39
        c[sole]=rgb('1d2023');R[sole]=.82
        H[sole]=.14*grain[sole]+.55*(np.cos(y[sole]*4.3)>0)
        welt=abs(z-2.18)<.18
        c[welt]=rgb('464747');H[welt]+=.57
        for line in [abs(toe+16),abs(toe+15.45),abs(y-5.4),abs(z-2.65),abs(z-12.7),abs(z-13.25)]:
            edge=(line<.14)&~sole
            stitch=edge&(((x+y+z)*1.7%1)<.61)
            c[edge]*=.63;H[edge]-=.57
            c[stitch]=rgb('605e56');H[stitch]+=.95
        patch=(z>14)&(z<18)
        c[patch]=rgb('24282b');R[patch]=.76;H[patch]+=.35
        H[patch]+=.12*np.cos(20*z[patch])
    else:
        palm=z<101
        c[palm]=rgb('20252a');R[palm]=.79
        H+=.14*np.sin(x*12)*np.cos(y*11)
    write('Gear'+kind,pad(np.clip(c+(grain*3+noise(n,60)*2)[:,:,None],0,255).astype('uint8'),valid))
    maps('Gear'+kind,H,R,M,valid)
def cloth(size):
    data=coords(*prepare(size))
    valid=data[:,:,3]>0
    x,h,z,key=data.transpose(2,0,1)
    arm=((key>1001)&(key<=1289))|((key>1697)&(key<=1985))
    trunk=(key<=590)&(h<1555)&valid
    leg=(key>590)&(key<=1985)&~arm
    X=abs(x)*(1 if size=='Pilot' else 1.082)
    H=h*(1 if size=='Pilot' else 1.033)
    axial=(X-305)*.6-(H-1325)*.8
    weave=cv2.imread(str(qa/'Weave_height.png'),0).astype('f')
    weave=np.tile((weave-weave.mean())/weave.std(),(3,3))
    grain=noise(N,N)
    mottling=noise(N,39)*.019+noise(N,120)*.013+weave*.012+grain*.025
    for faction in FACTIONS:
        for group,roles in [('Flight',['Flight']),('Dress',['Command']),('Work',[r for r in service if r!='Command']),('Deck',deck)]:
            label=f'{faction}_{size}_{group}'
            print(label,flush=True)
            tall=group=='Dress'
            yoke=H-(1370 if tall else 1390 if group=='Flight' else 1430)-(x*.45 if tall else X*(-.34 if faction=='Marakan' else .2))
            height=weave*.095+grain*.11
            rough=.74+grain*.032+weave*.021
            metal=np.zeros_like(h)
            tint=1+mottling
            panel=trunk&(yoke>0)
            rough[panel]=.41 if tall else .58
            zipper=trunk&(z>0)
            zipX=abs(x-(62 if tall else 0))
            tape=zipper&(zipX<10)&(H>1010)
            teeth=tape&(zipX<3.7)&((H+2*(x>0))%6<4)
            outside,offset=trouser_seam(x,h,z,key,size)
            stripe=outside&(abs(offset)<14)
            cargo=leg&(X>105)&(H>625)&(H<853)&(offset>28)
            flap=cargo&(H>803)
            chest=zipper&(abs(X-100)<61)&(abs(H-1190)<72)
            reinf=leg&(((H-521)/87)**2+((X-128)/68)**2<1)&(offset>24)
            for mask in [chest,cargo,reinf,flap,tape,stripe]:
                height[mask]+=.69
                tint[mask]*=.90
                rough[mask]-=.085
            height[teeth]+=.95;metal[teeth]=.87;rough[teeth]=.33
            seams=[(trunk,yoke,x),(trunk,H-1025,x),(arm,axial+50,z),(arm,axial-182,z),
                (zipper,zipX-10,H),(outside,abs(offset)-14,H),(cargo,H-806,z),
                (cargo,abs(H-740)-109,z),(cargo,X-109,H),(cargo,offset-30,H),
                (zipper,np.maximum(abs(X-100)-61,abs(H-1190)-72),X+H),
                (zipper&(abs(X-100)<61),H-1226,X)]
            for reg,dist,along in seams:
                line=reg&(abs(dist)<2.4)
                thread=reg&(abs(abs(dist)-4.6)<1.4)&(along%7<4.4)
                height[line]-=.67;tint[line]*=.76
                height[thread]+=.55;tint[thread]*=1.24
            maps(label,height,rough,metal,valid)
            for role in roles:
                name=f'{faction}_{size}_{role}'
                img=cv2.imread(str((ROOT if role=='Flight' else out)/(name+'.png')))
                if img.shape[0]!=N:img=cv2.resize(img,(N,N),interpolation=cv2.INTER_AREA)
                pix=img.astype('f')
                grey=pix.mean(2,keepdims=True)
                pix=(pix-grey)*(.75 if group=='Deck' else .69)+grey*.88+4
                pix[tape]=rgb('262c31')
                pix[teeth]=rgb('89877c')
                pix*=tint[:,:,None]
                write(name,pad(np.clip(pix,0,255).astype('uint8'),valid))
if __name__=='__main__':
    fabric()
    for size in ('Pilot','Zuri'):cloth(size)
    for name in ('Gloves','Boots','DutyBoots'):gear(name)

    import FinishFlight
    FinishFlight.finish()
