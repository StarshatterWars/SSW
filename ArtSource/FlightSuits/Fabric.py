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
def cloth(size,factions=FACTIONS):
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
    for faction in factions:
        for group,roles in [('Flight',['Flight']),('Dress',['Command']),('Work',[r for r in service if r!='Command']),('Deck',deck)]:
            if faction in ('Pirate','Dantari') and group!='Flight':continue
            label=f'{faction}_{size}_{group}'
            print(label,flush=True)
            tall=group=='Dress'
            yoke=H-(1370 if tall else 1390 if group=='Flight' else 1430)-(x*.45 if tall else X*(-.34 if faction=='Marakan' else .2))
            leather=tall and faction=='Alliance'
            if leather:
                S=x*(1 if size=='Pilot' else 1.082)
                yoke=H-1370.
            flight=group=='Flight' and faction=='Alliance'
            if flight:yoke=H-1270-.52*X
            height=weave*.095+grain*.11
            rough=.74+grain*.032+weave*.021
            metal=np.zeros_like(h)
            tint=1+mottling
            panel=trunk&(yoke>0)
            rough[panel]=.41 if tall else .58
            if flight:
                panel=trunk&(z>0)&(yoke>0)
                rib=np.cos(.64*X)
                rib[panel]=np.cos(.97*yoke[panel])
                height+=.082*rib
                tint*=1+.043*rib
                rough[:]=.69+.019*grain
                rough[panel]=.54
            if leather:
                # Suppress the woven thread pattern under the hide. Independent
                # seeded noise keeps all other garments bit-for-bit reproducible.
                panel,_=alliance_jacket(S,H,z,key,axial)
                rough[~panel]=.74+grain[~panel]*.032+weave[~panel]*.021
                hide=np.random.default_rng(911)
                def pores(n):
                    return cv2.resize(hide.standard_normal((n,n),dtype='f'),(N,N),interpolation=cv2.INTER_CUBIC)[panel]
                pebble=pores(590)
                dye=pores(46)
                height[panel]=.11*pebble+.038*grain[panel]+.048*dye
                rough[panel]=.45+.04*pebble+.023*dye
                tint[panel]=1+.027*pebble+.026*dye+.011*grain[panel]
            zipper=trunk&(z>0)
            zipX=abs(x-(62 if tall else 0))
            if leather:zipX=abs(S+115.)
            tape=zipper&(zipX<10)&(H>1010)
            teeth=tape&(zipX<3.7)&((H+2*(x>0))%6<4)
            outside,offset=trouser_seam(x,h,z,key,size)
            stripe=outside&(abs(offset)<14)
            cargo=leg&(X>105)&(H>625)&(H<853)&(offset>28)
            flap=cargo&(H>803)
            chest=zipper&(abs(X-100)<61)&(abs(H-1190)<72)
            reinf=leg&(((H-521)/87)**2+((X-128)/68)**2<1)&(offset>24)
            if leather:
                chest[:]=False
                tape[:]=False
                teeth[:]=False
                height[panel]+=.55
                cargo[:]=False
                flap[:]=False
                reinf[:]=False
            if flight:
                chest[:]=False
                reinf[:]=False
            if tall and not leather:
                facing,band,cuff,edging,braid,stud=marakan_coat(X,H,z,key,axial)
                for mask in (chest,cargo,flap,reinf,tape,teeth):mask[:]=False
                trim=edging|braid|stud
                rough[:]=.68+.023*grain
                rough[facing]=.55
                rough[trim]=.32
                metal[trim]=.78
                height[facing|band|cuff]+=.61
                height[trim]+=.72
                height[stud]+=1.46
                tint[facing]*=1+.045*np.sin(H[facing]*.48+np.sin(X[facing]*.19)*2)
            if flight or leather:
                belt=trunk&(abs(H-994)<39)
                buckle=belt&(z>0)&(X<(47 if leather else 26))&(abs(H-994)<20)
                height[belt]+=1.2
                height[buckle]+=1.35
                rough[buckle]=.28
                metal[buckle]=.83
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
            if leather:
                seams[0]=(trunk&~panel,yoke,x)
                seams[4]=(zipper&(H>1024),S+111,H)
                seams=seams[:5]+[(zipper&(H>1024),S,H),(outside,abs(offset)-14,H),(trunk,H-955,x)]
            if flight:
                chest[:]=False
                reinf[:]=False
            if flight:seams=[(zipper,yoke,x),(belt,H-1029,x),(zipper,zipX-10,H),(zipper&(X>63)&(X<165),H-1230-.5*X,X)]
            if tall and not leather:seams=[(trunk,H-1028,x),(outside,abs(offset)-14,H)]
            for reg,dist,along in seams:
                line=reg&(abs(dist)<2.4)
                thread=reg&(abs(abs(dist)-4.6)<1.4)&(along%7<4.4)
                height[line]-=.67;tint[line]*=.76
                height[thread]+=.55;tint[thread]*=1.24
            # Reserved UV island shared by the duty collar and shoulder tabs.
            duty=group in ('Dress','Work') or flight
            if duty:
                uv=np.s_[3:50,482:607]
                assert not valid[uv].any()
                yy,xx=np.mgrid[3:50,482:607]
                edge=np.minimum(np.minimum(xx-490,598-xx),np.minimum(yy-10,42-yy))
                piping=edge<2
                height[uv]=.13*grain[uv]+.2*(edge<4)+.35*piping
                rough[uv]=.415+.032*grain[uv]
                metal[uv]=0
                mapped=valid.copy()
                mapped[uv]=True
            maps(label,height,rough,metal,mapped if duty else valid)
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
                if duty:
                    pix[uv]=rgb(('492f29' if leather else '281e22') if tall else '222c37')
                    pix[uv][piping]=rgb(('94253a' if leather else 'bf7741') if tall else '343f47')
                    if flight:
                        pix[uv]=rgb('788486')
                        pix[uv][piping]=rgb('44515a')
                    pix[uv]*=1+.036*grain[uv][:,:,None]
                write(name,pad(np.clip(pix,0,255).astype('uint8'),mapped if duty else valid))
def auxiliary():
    import FlightImport, FinishFlight
    for size in ('Pilot','Zuri'):
        FlightImport.bake(*prepare(size),size,FlightImport.AUXILIARY)
        cloth(size,FlightImport.AUXILIARY)
    FinishFlight.finish(FlightImport.AUXILIARY)

def rank_metal():
    for suffix,values in [('',[(43,161,232),(30,27,26),(30,21,81),(64,39,24),(18,69,167),(22,16,151),(61,77,43),(68,140,162)]),
                          ('_N',[(255,128,128)]*8),
                          ('_ORM',[(232,68,255)]+[(36,78,255)]*7)]:
        tex=np.repeat(np.array(values,dtype=np.uint8),64,axis=0)
        assert cv2.imwrite(str(ROOT/'Insignia'/('MarakanRankMetal'+suffix+'.png')),np.tile(tex[None,:,:],(64,1,1)))
    # Three swatches for solid gold, silver and blue enamel on the sculpted pins.
    for suffix,values in [('',[(45,169,236),(207,194,180),(93,28,9)]),
                          ('_N',[(255,128,128)]*3),
                          ('_ORM',[(236,74,255),(244,67,255),(12,61,255)])]:
        tex=np.repeat(np.array(values,dtype=np.uint8),64,axis=0)
        assert cv2.imwrite(str(ROOT/'Insignia'/('RankMetal'+suffix+'.png')),np.tile(tex[None,:,:],(64,1,1)))

if __name__=='__main__':
    rank_metal()
    fabric()
    for size in ('Pilot','Zuri'):cloth(size)
    for name in ('Gloves','Boots','DutyBoots'):gear(name)

    import FinishFlight
    FinishFlight.finish()
    auxiliary()
