"""Extract untrimmed Audiate speech from a saved project and check every cue against the script."""
from pathlib import Path
import json
import sys
import wave
import numpy as np

root = Path(__file__).resolve().parents[1]
pa = root/'ArtSource/Audio/StationPA'

def read_project(folder):
    project, = Path(folder).glob('*.audiate')
    data = json.loads(project.read_text(encoding='utf-8-sig'))
    track = data['timeline']['sceneTrack']['scenes'][0]['csml']['tracks'][0]
    media = sorted(track['medias'], key=lambda x:x['start'])
    words = track['parameters']['transcription']['keyframes']
    rate = data['editRate']
    sources = {s['id']:project.parent/s['src'] for s in data['sourceBin']}
    chunks = []
    for item in media:
        with wave.open(str(sources[item['src']]),'rb') as f:
            assert (f.getframerate(),f.getnchannels(),f.getsampwidth()) == (44100,1,2)
            count = round(44100*item['duration']/rate)
            # Audiate can report twice the actual PCM frame count in the WAV header.
            audio = f.readframes(f.getnframes())
            assert item['mediaStart']==0 and len(audio)==2*count
        text = ' '.join(json.loads(w['value'])['text'] for w in words
                       if item['start'] <= w['time'] < item['start']+item['duration'])
        chunks.append((text,audio))
    return chunks

def write(path,raw):
    with wave.open(str(path),'wb') as f:
        f.setparams((1,2,44100,0,'NONE',''))
        f.writeframes(raw)

def export(name,folder):
    chunks = read_project(folder)
    if name=='GroundBase':
        lines=json.loads((pa/'Announcements.json').read_text(encoding='utf-8-sig'))[name]
        assert ' '.join(lines)==' '.join(s for s,_ in chunks)
        master=b"".join(raw for _,raw in chunks)
        t=0
        times=[]
        for line in lines:
            times.append(t/44100)
            while line:
                phrase,raw=chunks.pop(0)
                assert line.startswith(phrase)
                line=line[len(phrase):].strip()
                t+=len(raw)//2
        assert not chunks
        write(pa/'GroundBase.wav',master)
        print('GroundBase',times)
        return
    assert name in ('Orion','Manticore')
    nav=json.loads((pa/'Navigation.json').read_text())
    nav['BreakingOrbit']=name+' breaking orbit.'
    systems={json.loads(f.read_text(encoding='utf-8-sig'))['name'] for f in
             (root/'Content/GameData/Galaxy').glob('* System/*.json')}
    assert set(nav)=={'BreakingOrbit','EnteringOrbit'} | {
        action+'_'+system for system in systems for action in ('Arriving','Departing','Jumping')}
    assert len(chunks)==len(nav)
    target=pa/name
    target.mkdir(exist_ok=True)
    for (key,expected),(text,raw) in zip(nav.items(),chunks):
        assert text==expected,(key,text,expected)
        assert .5<len(raw)/88200<5 and np.std(np.frombuffer(raw,'<i2'))>60,key
        write(target/(key+'.wav'),raw)
    print(name,len(chunks),'verified navigation calls')

if __name__=='__main__':
    export(*sys.argv[1:])
