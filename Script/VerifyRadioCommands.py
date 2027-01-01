"""Verify Audiate command clips against each bank's manifest and master PCM."""
import argparse
import csv
import hashlib
import json
import wave
from pathlib import Path

import numpy as np


def read_pcm(path):
    with wave.open(str(path)) as wav:
        if wav.getparams()[:3] != (1, 2, 44100):
            raise ValueError(f"Unexpected audio format in {path}")
        data = wav.readframes(wav.getnframes())
        if not data or len(data) != wav.getnframes() * 2:
            raise ValueError(f"Missing or truncated PCM in {path}")
        return data


EXTRAS = {"NavalAviation":32, "PilotATIS":26, "PoliceCustoms":8, "ShipNamesExtra":61}


def verify(root, banks, batch="001-Commands", supplemental=None):
    hashes = set()
    commands = None
    for bank in banks:
        folder = root / str(bank)
        master = read_pcm(folder / (batch + ".wav"))
        digest = hashlib.sha256(master).digest()
        if digest in hashes:
            raise ValueError(f"Duplicate master in {folder}")
        hashes.add(digest)
        if batch in EXTRAS:
            sheet = (supplemental or root.parent/"RecordingBatch") / (batch+".csv")
            with sheet.open(encoding="utf-8-sig", newline="") as stream:
                rows = [r for r in csv.DictReader(stream) if r["Bank"] == str(bank)]
        else:
            with (folder / "Session/Takes.csv").open(encoding="utf-8-sig", newline="") as stream:
                rows = [r for r in csv.DictReader(stream) if r["Script"] == batch + ".txt"]
        out = folder / "Review" / batch
        cuts = json.loads((out / "cuts.json").read_text(encoding="utf-8"))
        names = [row["WAV"] for row in rows]
        if commands is None:
            commands = names
        if (len(set(names)) != len(rows) or len(rows) != EXTRAS.get(batch,28 if batch == "070-Radio" else 32) or names != commands or len(rows) != len(cuts)
                or {p.name for p in out.glob("*.wav")} != set(names)):
            raise ValueError(f"Unexpected command list in {out}")
        offset = 0
        for row, cut in zip(rows, cuts):
            path = out / row["WAV"]
            pcm = read_pcm(path)
            end = offset + len(pcm) // 2
            if (row["Bank"] != str(bank) or cut["file"] != path.name
                    or cut["spoken"] != row["Say"] or cut["asset"] != row["UE asset"]
                    or (cut["start"], cut["end"]) != (offset, end)
                    or pcm != master[offset * 2:end * 2]):
                raise ValueError(f"Manifest or master mismatch in {path}")
            levels = np.abs(np.frombuffer(pcm, dtype="<i2").astype(np.int32))
            if levels.max() >= 32767 or np.count_nonzero(levels > 160) < 441:
                raise ValueError(f"Check clipping or silence in {path}")
            if (offset and levels[:882].max() > 160) or (
                    end * 2 < len(master) and levels[-882:].max() > 160):
                raise ValueError(f"Check cut near speech in {path}")
            offset = end
        if offset * 2 != len(master):
            raise ValueError(f"Unmatched audio at end of {folder}")
        print(bank, rows[0]["MetaHuman"], rows[0]["Audiate"], len(cuts), "verified")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("banks", type=int, nargs="*")
    parser.add_argument("--batch", choices=list(EXTRAS)+["001-Commands", "002-Commands"] + [f"{i:03}-Radio" for i in range(3, 71)], default="001-Commands")
    args = parser.parse_args()
    verify(args.root, args.banks or range(1, 17), args.batch)
