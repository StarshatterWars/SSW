"""Bake only missing CVL patches and the four school emblems."""
from pathlib import Path
import numpy as np
from FleetEmbroidery import bake
from SquadronRoll import roll

out=Path(__file__).parent/'Insignia'
units={key for side,row,name,key,kind,num in roll()
       if num in (901,902,903,904) or not (out/f'Squadron_{key}.png').exists()}
if __name__=='__main__':
    y,x=np.mgrid[-256:256,-256:256].astype('f')
    r=np.hypot(x,y)
    bake(out,np.sin(1.45*x+.93*y)*np.cos(1.05*y-.84*x),
         np.sin(144*np.arctan2(y,x)),(r>225)&(r<248),units)
    print(sorted(units))
