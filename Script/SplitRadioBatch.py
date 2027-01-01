"""Split an audited Audiate recording by reviewed pause numbers. No overwrites."""
import csv
import json
import argparse
import wave
from pathlib import Path

import numpy as np


def inspect(source, pause_blocks=15):
    with wave.open(str(source)) as f:
        if (f.getnchannels(), f.getsampwidth(), f.getframerate()) != (1, 2, 44100):
            raise ValueError("Expected 44.1 kHz 16-bit mono")
        raw = f.readframes(f.getnframes())
    signal = np.frombuffer(raw, dtype="<i2").astype(np.int32)
    if np.max(abs(signal)) >= 32767:
        raise ValueError("Check clipping before cutting")
    blocks = abs(signal[:len(signal)//441*441].reshape(-1, 441))
    voiced = np.flatnonzero(blocks.max(axis=1) > 160)
    gaps = np.flatnonzero(np.diff(voiced) > pause_blocks)
    return raw, voiced, gaps


def cut(source, joins, pause_blocks=15):
    raw, voiced, gaps = inspect(source, pause_blocks)
    with (source.parent/"Session/Takes.csv").open(encoding="utf-8-sig", newline="") as file:
        rows = [r for r in csv.DictReader(file) if r["Script"] == source.stem+".txt"]
    if joins is None:
        for i, (a,b) in enumerate(zip([0,*(gaps+1)], [*gaps,len(voiced)-1]),1):
            print(i,round(voiced[a]/100,2),round(voiced[b]/100,2))
        return
    bounds = [gap for number,gap in enumerate(gaps,1) if number not in joins]
    if len(rows)!=len(bounds)+1 or len(joins)!=len(gaps)-len(bounds):
        raise ValueError("Reviewed pauses do not match the take list")
    cuts = [0,*[int((voiced[g]+voiced[g+1]+1)*441//2) for g in bounds],len(raw)//2]
    out = source.parent / "Review" / source.stem
    out.mkdir(exist_ok=False,parents=True)
    report=[]
    for r,left,right in zip(rows,cuts,cuts[1:]):
        name=r['WAV']
        assert Path(name).name==name and name.endswith('.wav') and not (out/name).exists()
        with wave.open(str(out/name),'wb') as f:
            f.setparams((1,2,44100,0,'NONE','not compressed'))
            f.writeframes(raw[2*left:2*right])
        with wave.open(str(out/name),'rb') as f:
            assert f.readframes(f.getnframes())==raw[2*left:2*right]
        report.append(dict(file=name,spoken=r["Say"],start=left,end=right,asset=r["UE asset"]))
    (out/"cuts.json").write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(len(rows),"WAVs verified against",source,"without dropping samples")


if __name__ == "__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("source",type=Path)
    parser.add_argument("joins",type=int,nargs="*")
    parser.add_argument("--pause",type=int,default=15,help="Minimum pause in 10 ms blocks")
    args=parser.parse_args()
    if args.pause < 1:
        parser.error('--pause must be positive')
    cut(args.source, set(args.joins) if args.joins else None, args.pause)
