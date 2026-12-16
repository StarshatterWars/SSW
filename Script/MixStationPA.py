"""Prepare timed PA masters from Audiate exports, keeping navigation cues separate."""
import json, subprocess, sys, wave
import imageio_ffmpeg
import numpy as np
from BuildStationAmbience import sr, root, out, write

pa = root/'ArtSource/Audio/StationPA'
scripts = json.loads((pa/'Announcements.json').read_text(encoding='utf-8-sig'))

boundaries = {
    'Orion': [6.235,12.855,20.43,26.51,32.71,39.705,46.355,52.74],
    'Manticore': [6.62,11.47,16.26,23.245,28.17,34.215,39.535,45.73],
    'GroundBase': [6.243,11.572,17.763,24.555,30.041,38.008,43.416,49.241],
}

def voice(file):
    raw = subprocess.check_output([imageio_ffmpeg.get_ffmpeg_exe(),'-v','error','-i',str(file),
        '-af','highpass=f=180,lowpass=f=6500,acompressor=threshold=0.09:ratio=3:attack=8:release=120',
        '-ar',str(sr),'-ac','1','-f','f32le','-'])
    return np.frombuffer(raw,'<f4')

def mix(name,cuts):
    a=voice(pa/(name+'.wav'))
    assert len(cuts)==len(scripts[name])-1
    i=list(scripts).index(name)
    with wave.open(str(out/(name+'Bed.wav')),'rb') as w:
        assert (w.getframerate(),w.getnchannels(),w.getnframes())==(sr,2,600*sr)
        bed=np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,2)/32768.
    bed*=.022/np.std(bed)
    for k,clip in enumerate(np.split(a,[round(c*sr) for c in cuts])):
        start=round((14+67*k+(0,5,-4,9,-2,3,0,-5,8)[k])*sr)
        assert 2<len(clip)/sr<24
        t=np.arange(sr*2)/sr
        cue=np.zeros_like(t)
        for j,f in enumerate([(587,880),(440,330),(659,784)][i]):
            d=np.maximum(0,t-j*.33)
            cue+=.085*(np.sin(2*np.pi*f*d)+.18*np.sin(4*np.pi*f*d))*np.exp(-4*d)*(1-np.exp(-85*d))
        cue_start=start
        start+=round(1.2*sr)
        sound=clip*min(.095/np.std(clip),.58/np.max(abs(clip)))
        fade=np.linspace(0,1,160)
        sound[:160]*=fade
        sound[-160:]*=fade[::-1]
        # Extract the PA stem separately so in-game playlists can vary the timing.
        stem=np.zeros((round(1.2*sr)+len(sound)+round(.16*sr),2),'f')
        stem[:len(cue)]+=cue[:,None]
        for delay,gain in [(0,[1,1]),(.039,[.12,.06]),(.068,[.04,.09]),(.124,[.035,.02])]:
            j=start-cue_start+int(sr*delay)
            stem[j:j+len(sound)]+=sound[:,None]*gain
        bed[cue_start:cue_start+len(stem)]+=stem
        (pa/name).mkdir(exist_ok=True)
        write(pa/name/f'Routine_{k+1:02d}.wav',stem)
    print(name,len(bed)/sr,'peak',abs(bed).max(),'rms',np.std(bed))
    assert abs(bed).max()<.99
    write(pa/(name+'_10min.wav'),bed)

if __name__=='__main__':
    for name in sys.argv[1:] or scripts:
        mix(name,boundaries[name])
