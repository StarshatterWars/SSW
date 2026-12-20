"""Finish flight fabric and remove bright printed borders on load-bearing webbing."""
from pathlib import Path
import cv2,numpy as np
def mount(image,root,name,mask,u,v):
    emblem=cv2.imread(str(root.parent/'SquadronIcons'/(name+'-Patch.png')),cv2.IMREAD_UNCHANGED)
    assert emblem.shape[2]==4
    mask=mask&(u>=0)&(u<1)&(v>=0)&(v<1)
    assert mask.sum()>500
    mark=emblem[(v[mask]*emblem.shape[0]).astype(int),(u[mask]*emblem.shape[1]).astype(int)]
    alpha=mark[:,3:]/255.
    image[mask]=mark[:,:3]*alpha+image[mask]*(1-alpha)

def patches(root):
    # Separate fabric disc with a corded border, radial edge stitches and twill.
    out=root/'Insignia'
    out.mkdir(exist_ok=True)
    y,x=np.mgrid[-256:256,-256:256].astype('f')
    r=np.hypot(x,y)
    cord=np.sin(144*np.arctan2(y,x))
    twill=np.sin(1.45*x+.93*y)*np.cos(1.05*y-.84*x)
    rim=(r>225)&(r<248)
    h=.16*twill
    h[rim]=.48*cord[rim]+2.1*np.sin((r[rim]-225)*np.pi/23)
    normal=np.stack([np.ones_like(x),-np.gradient(h,axis=0),-np.gradient(h,axis=1)],2)
    normal/=np.linalg.norm(normal,axis=2,keepdims=True)
    assert cv2.imwrite(str(out/'Squadron_N.png'),np.clip(127.5*(1+normal),0,255).astype('uint8'))
    orm=np.stack([np.zeros_like(x),189+14*twill,250-18*rim],2)
    assert cv2.imwrite(str(out/'Squadron_ORM.png'),orm.astype('uint8'))
    # UV-mapped black hook-and-loop tape, with separate twill normal and matte finish.
    ty,tx=np.mgrid[:168,:512].astype('f')
    weave=np.sin(1.67*tx+.91*ty)*np.cos(1.13*ty-.85*tx)
    nh=.24*weave
    n=np.stack([np.ones_like(tx),-np.gradient(nh,axis=0),-np.gradient(nh,axis=1)],2)
    n/=np.linalg.norm(n,axis=2,keepdims=True)
    maps={'':np.stack((21+weave,18+weave,17+weave),2),'_N':127.5*(1+n),
          '_ORM':np.stack((tx*0,208+weave*12,tx*0+248),2)}
    for suffix,tex in maps.items():
        assert cv2.imwrite(str(out/('NameTape'+suffix+'.png')),tex.clip(0,255).astype('uint8'))
    from FleetEmbroidery import bake
    bake(out,twill,cord,rim)

def alliance_patch(arm,x,z,X,H):
    # Match the outboard insignia in FlightImport.bake. The previous axial
    # strip also protected the entire underside of the sleeve from dyeing.
    axial=(X-305)*.6-(H-1325)*.8
    radial=(X-305)*.8+(H-1325)*.6
    u=((z+16)*.88-radial*.475)/112
    v=(axial+127)/118
    return arm&(x>0)&(radial*.88+(z+16)*.475>25)&(u*u+v*v<.25)

def blue_back(image,x,H,z,key):
    # Carry the blue back up to the sewn panel boundary instead of painting
    # a height band across creased cloth. Extend into empty UV padding only.
    back=(key>0)&(key<=590)&(H>=1555)&(abs(x)<155)&(z<0)
    mask=back|((key==0)&(cv2.dilate(back.astype('uint8'),np.ones((4,4),np.uint8))>0))
    grey=image[mask].astype('f').mean(axis=1,keepdims=True)
    image[mask]=np.clip(grey*np.array([1.29,.81,.51]),0,255)
    return mask

def finish(auxiliary=None):
    from Uniforms import coords,prepare
    root=Path(__file__).resolve().parent
    cv2.setNumThreads(2)
    if not auxiliary:patches(root)
    for size in ('Pilot','Zuri'):
        x,h,z,key=coords(*prepare(size)).transpose(2,0,1)
        arm=((key>1001)&(key<=1289))|((key>1697)&(key<=1985))
        X=abs(x)*(1 if size=='Pilot' else 1.082)
        H=h*(1 if size=='Pilot' else 1.033)
        original_patch=arm&(x>0)&(abs((X-305)*.6-(H-1325)*.8+13)<69)
        for faction in auxiliary or ['Alliance','Marakan']:
            patch=alliance_patch(arm,x,z,X,H) if faction=='Alliance' else original_patch
            name=f'{faction}_{size}_Flight'
            path=root/'PBR'/(name+'.png')
            src=cv2.imread(str(root/(name+'.png')))
            c=cv2.resize(src,(1536,1536),interpolation=cv2.INTER_AREA).astype('f')
            image=cv2.imread(str(path)).astype('f')
            mask=(c.mean(2)>134)&~patch
            web=(key<=590)&(abs(X-114)<20)&(z>0)&(H>1020)
            dark=(c.mean(2)>170)&~patch
            image[~patch]*=.86
            image[mask]*=.61
            image[dark]*=.85
            image[web]*=.83
            np.clip(image,0,255,out=image)
            if faction=='Alliance':
                axial=(X-305)*.6-(H-1325)*.8
                radial=(X-305)*.8+(H-1325)*.6
                blue_back(image,x,H,z,key)
                side=arm&(x<0)&(radial*.88+(z+16)*.475>25)
                mount(image,root,'CV6-Orion',side,.5+((z+16)*.88-radial*.475)/112,.5+(axial+127)/118)
            cv2.imwrite(str(path),image.astype('uint8'))

if __name__=="__main__":finish()
