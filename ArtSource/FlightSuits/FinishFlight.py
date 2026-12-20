"""Finish flight fabric and remove bright printed borders on load-bearing webbing."""
from pathlib import Path
import cv2,numpy as np
def finish():
    from Uniforms import coords,prepare
    root=Path(__file__).resolve().parent
    cv2.setNumThreads(2)
    for size in ('Pilot','Zuri'):
        x,h,z,key=coords(*prepare(size)).transpose(2,0,1)
        arm=((key>1001)&(key<=1289))|((key>1697)&(key<=1985))
        X=abs(x)*(1 if size=='Pilot' else 1.082)
        H=h*(1 if size=='Pilot' else 1.033)
        patch=arm&(x>0)&(abs((X-305)*.6-(H-1325)*.8+13)<69)
        for faction in ['Alliance','Marakan']:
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
            cv2.imwrite(str(path),image.astype('uint8'))

if __name__=="__main__":finish()
