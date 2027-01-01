"""Group 32-line take sheets into 128-line recording runs without changing UE paths."""
import argparse
import csv
import json
import re
import tempfile
import wave
from pathlib import Path

import numpy as np

from VerifyRadioCommands import EXTRAS, verify

ROOT = Path(__file__).resolve().parents[1] / "ArtSource/Audio/Vox/Audiate"


def plan(bank, first):
    folder = ROOT / str(bank)
    if first == 71:
        rows = []
        for sheet, count in EXTRAS.items():
            with (ROOT.parent/"RecordingBatch"/(sheet+".csv")).open(encoding="utf-8-sig", newline="") as stream:
                subset = [dict(r,Script=sheet+".txt") for r in csv.DictReader(stream) if r["Bank"] == str(bank)]
            if [int(r["Line"]) for r in subset] != list(range(1,count+1)):
                raise ValueError(sheet)
            rows.extend(subset)
        if len(set(r["WAV"].lower() for r in rows)) != len(rows):
            raise ValueError("Duplicate supplemental take")
        return folder, "071-Supplemental", list(EXTRAS), rows
    last = min(first + 3, 70)
    sheets = [f"{i:03}-Radio" for i in range(first, last + 1)]
    with (folder / "Session/Takes.csv").open(encoding="utf-8-sig", newline="") as f:
        rows = [r for r in csv.DictReader(f) if r["Script"][:-4] in sheets]
    expected = [(s, i + 1) for s in sheets for i in range(28 if s == "070-Radio" else 32)]
    if [(r["Script"][:-4], int(r["Line"])) for r in rows] != expected:
        raise ValueError(f"Missing or unordered entries in {folder}")
    if len({r["WAV"].lower() for r in rows}) != len(rows):
        raise ValueError("Duplicate WAV destination")
    return folder, f"{first:03}-{last:03}-Radio", sheets, rows


def prepare():
    out = ROOT / "RecordingRuns"
    out.mkdir(exist_ok=True)
    for start in [*range(5, 71, 4),71]:
        folder, name, sheets, rows = plan(1, start)
        reference = [(r["Say"], r["WAV"]) for r in rows]
        for bank in range(2, 17):
            if reference != [(r["Say"], r["WAV"]) for r in plan(bank, start)[3]]:
                raise ValueError(f"Bank {bank} differs for {name}")
        lines = [re.sub(r"\bEW\b", "E W", r["Say"]) for r in rows]
        lines = [line[:1].upper() + line[1:] for line in lines]
        path = out / (name + ".txt")
        script = "\n\n".join(lines) + "\n"
        if path.exists() and path.read_text(encoding="utf-8") != script:
            raise ValueError(f"Existing edits in {path}")
        if not path.exists():
            path.write_text(script, encoding="utf-8")
        print(name, len(lines))


def wav(path, audio):
    with wave.open(str(path), "wb") as out:
        out.setparams((1, 2, 44100, 0, "NONE", "not compressed"))
        out.writeframes(audio.astype("<i2").tobytes())


def split(bank, first, pause, joins, preview):
    folder, name, sheets, rows = plan(bank, first)
    source = folder / (name + ".wav")
    with wave.open(str(source)) as f:
        if f.getparams()[:3] not in ((2, 2, 44100), (1, 2, 44100)):
            raise ValueError("Expected 44.1 kHz 16-bit PCM")
        pcm = np.frombuffer(f.readframes(f.getnframes()), "<i2").reshape(-1, f.getnchannels())
        if len(pcm) != f.getnframes() or not np.array_equal(pcm[:, 0], pcm[:, -1]):
            raise ValueError("Incomplete recording or different L/R channels")
    audio = pcm[:, 0].astype(np.int32)
    if np.max(abs(audio)) >= 32767:
        raise ValueError(f"Review {np.sum(abs(audio)>=32767)} clipped samples in {source}")
    voiced = np.flatnonzero(abs(audio[:len(audio)//441*441]).reshape(-1,441).max(1) > 160)
    gaps = np.flatnonzero(np.diff(voiced) > pause)
    keep = [g for i, g in enumerate(gaps, 1) if i not in joins]
    starts = voiced[np.r_[0, np.array(keep, dtype=int)+1]]
    ends = voiced[np.r_[np.array(keep, dtype=int), len(voiced)-1]]
    print(bank, name, len(starts), "segments", round(len(audio)/44100,2), "seconds")
    if preview:
        for i,(a,b) in enumerate(zip(starts,ends),1):
            print(i, a/100, b/100, b-a, rows[i-1]["Say"] if i<=len(rows) else "")
        return
    if len(gaps)-len(keep)!=len(joins) or len(starts)!=len(rows):
        raise ValueError("Review pause boundaries with --preview")
    bounds = [0, *[int((voiced[g]+voiced[g+1]+1)*441//2) for g in keep], len(audio)]
    review = folder / "Review"
    review.mkdir(exist_ok=True)
    if any((folder/(s+".wav")).exists() or (review/s).exists() for s in sheets):
        raise FileExistsError("Existing cuts or masters, will not overwrite")
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        tmp = Path(tmp)
        staging = tmp / str(bank)
        (staging/"Session").mkdir(parents=True)
        (staging/"Session/Takes.csv").write_bytes((folder/"Session/Takes.csv").read_bytes())
        for s in sheets:
            out = staging / "Review" / s
            out.mkdir(parents=True)
            indices = [i for i,r in enumerate(rows) if r["Script"] == s+".txt"]
            origin = bounds[indices[0]]
            wav(staging/(s+".wav"), audio[origin:bounds[indices[-1]+1]])
            report = []
            for i in indices:
                r = rows[i]
                filename = r["WAV"]
                if Path(filename).name != filename or not filename.endswith(".wav"):
                    raise ValueError(filename)
                a,b = bounds[i:i+2]
                wav(out/filename, audio[a:b])
                report.append(dict(file=filename, spoken=r["Say"], start=a-origin,
                                   end=b-origin, asset=r["UE asset"]))
            (out/"cuts.json").write_text(json.dumps(report,indent=2), encoding="utf-8")
            verify(tmp, [bank], s, ROOT.parent/"RecordingBatch")
        for s in sheets:
            (staging/(s+".wav")).rename(folder/(s+".wav"))
            (staging/"Review"/s).rename(review/s)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--prepare", action="store_true")
    parser.add_argument("--bank", type=int, choices=range(1,17))
    parser.add_argument("--first", type=int, choices=[*range(5,71,4),71], default=5)
    parser.add_argument("--pause", type=int, default=15)
    parser.add_argument("--join", type=int, nargs="+", default=[])
    parser.add_argument("--preview", action="store_true")
    args = parser.parse_args()
    if args.prepare:
        prepare()
    elif args.bank and args.pause > 0:
        split(args.bank, args.first, args.pause, set(args.join), args.preview)
    else:
        parser.error("Use --prepare or --bank N and a positive pause")
