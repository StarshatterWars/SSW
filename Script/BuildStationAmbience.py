"""Create original stereo environments for the Orion, Manticore and ground PA masters."""
from pathlib import Path
import numpy as np
import wave
import sys

root = Path(__file__).resolve().parents[1]
out = root/'Saved/StationPA'
out.mkdir(exist_ok=True)
sr = 24000
def write(path, stereo):
    with wave.open(str(path),'wb') as w:
        w.setparams((2,2,sr,0,'NONE',''))
        w.writeframes((np.clip(stereo,-.99,.99)*32767).astype('<i2').tobytes())

def band(seconds,lo,hi):
    n=int(sr*seconds)
    f=np.fft.rfftfreq(n,1/sr)
    env=np.minimum(1,f/lo)**2/(1+(f/hi)**4)
    a=np.fft.irfft(np.fft.rfft(rng.normal(size=n))*env,n=n)
    return (a/a.std()).astype('f')

def envmix(index,name):
    global rng
    rng=np.random.default_rng(2240+index)
    mix=np.zeros((600*sr,2),'f')
    def add(time,sig,pan=.5):
        i=int(sr*time)
        sig=sig[:len(mix)-i]
        mix[i:i+len(sig),0]+=sig*np.sqrt(1-pan)
        mix[i:i+len(sig),1]+=sig*np.sqrt(pan)
    def tone(t,f):return np.sin(2*np.pi*f*t)
    def sweep(start,seconds,direction,level):
        t=np.arange(seconds*sr)/sr
        p=t/seconds
        angle=(1-direction)/2+direction*p
        wave=(tone(t,92-13*p)+.35*tone(t,272-32*p)+band(seconds,130,750)*1.4+
              band(seconds,35,115)*2)*np.sin(np.pi*p)**3*level
        add(start,wave,angle)
    for start in range(-10,600,10):
        t=np.arange(20*sr)/sr
        window=np.sin(np.pi*t/20)**2
        now=start+t
        freq=(52,39,61)[index]
        phase=2*np.pi*freq*now+.45*tone(now,.076)
        hum=(np.sin(phase)+.34*np.sin(2*phase)+.21*np.sin(3*phase+.5*tone(now,.14))) * (.015 if index!=2 else .004)
        hum+=.003*tone(now,(212.1,155.5,323)[index])*(1+.33*tone(now,.083))
        for side in (0,1):
            wind=band(20,52 if index!=2 else 85,(230,175,370)[index])*.008
            wind+=band(20,260,(1150,850,1820)[index])*.0035
            wind+=band(20,1400,4900)*.00075
            wind*=1+.23*tone(now,.032)+.12*tone(now,.17)
            a=window*(wind+hum*.72)
            add(max(start,0),a[max(0,-start)*sr:],side)
    for start in range(17,580,27):
        side=rng.uniform(.08,.92)
        t=np.arange(2*sr)/sr
        # Latch, pneumatic slide, stop.
        a=.008*band(2,410,2900)*np.sin(np.pi*t/2)**3
        for hit in (0,1.55):
            dt=t-hit
            a+=(dt>=0)*np.exp(-np.maximum(dt,0)*13)*(.014*tone(dt,126)+.009*band(2,190,760))
        add(start+rng.uniform(0,6),a,side)
    for start in range(28,560,(91,76,54)[index]):
        sweep(start+rng.uniform(0,7),rng.integers(10,17),rng.choice([-1,1]),.006 if index<2 else .010)
    for start in range(38,580,64):
        for step in range(11):
            t=np.arange(sr//3)/sr
            a=(.028*band(1/3,72,236)+.009*band(1/3,485,1800))*np.exp(-t*31)
            add(start+step*.49+rng.uniform(-.04,.04),a*np.sin(np.pi*(step+1)/12),.12+.07*step)
    # Joinable ambience under the PA, with a short click-free fade at each boundary.
    fade=np.linspace(0,1,sr*2)[:,None]
    mix[:len(fade)]*=fade
    mix[-len(fade):]*=fade[::-1]
    write(out/(name+'Bed.wav'),mix)

if __name__=='__main__':
    for i,name in enumerate(('Orion','Manticore','GroundBase')):
        envmix(i,name)
