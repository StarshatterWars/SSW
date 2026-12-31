"""Finish the Training Introduction with a shorter shuttle approach and a mixed score."""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

from cinematic_quote_cards import SECONDS, card, load_quote
from render_cutscenes import ROOT, encoder, select_video_encoder

SCORE = ROOT / "ArtSource/Audio/Music/Intro/SS_TGS_Main-Theme.wav"


def finish(source: Path, destination: Path, approach: float, final: float, ffmpeg: str) -> None:
    manifest = json.loads(source.with_suffix(".render.json").read_text(encoding="utf-8-sig"))
    end = manifest["Duration"]
    if source.resolve() == destination.resolve() or manifest["Scene"] != "Intro":
        raise ValueError("Use a raw Intro capture and a separate destination.")
    if not 0 < approach <= final < end - 12:
        raise ValueError("Supply the opening cut and the start of the final approach in capture seconds.")
    quote = load_quote(1, manifest["Scene"])
    story_duration = approach + end - final
    duration = story_duration + SECONDS
    encoder_name, video_args = select_video_encoder(ffmpeg, "auto")
    graph = (
        "[0:v]split=2[opening][arrival];[0:a]asplit=2[radio][landing];"
        f"[opening]trim=end={approach},setpts=PTS-STARTPTS[v0];"
        f"[radio]atrim=end={approach},asetpts=PTS-STARTPTS,afade=t=out:st={approach - .12}:d=0.12[a0];"
        f"[arrival]trim=start={final},setpts=PTS-STARTPTS[v1];"
        f"[landing]atrim=start={final},asetpts=PTS-STARTPTS,afade=t=in:d=0.12[a1];"
        "[v0][a0][v1][a1]concat=n=2:v=1:a=1[video][mission];"
        "[video]eq=gamma=1.14:contrast=1.015,"
        + ",".join(
            "drawtext=fontfile='C\\:/Windows/Fonts/seguisb.ttf':"
            f"text='{caption}':fontsize=36:fontcolor=white:box=1:boxcolor=0x07131f@0.72:"
            f"boxborderw=16:x=96:y=h-155:enable='between(t,{start},{stop})'"
            for caption, start, stop in (
                ("BOROVA ORBIT  /  TRAINING SHUTTLE PROTEUS", 5.3, 10.2),
                ("CV-71 ARCHON  /  TASK FORCE 3.7", 30, 35),
                ("PROTEUS  /  FINAL APPROACH", approach + .35, approach + 4.15),
                ("JANEK ORBIT  /  TRANSFER TO CVL-9 MENTOR", story_duration - 6.7, story_duration - 1.1),
            )
        )
        + ",format=yuv420p[story];"
        "[opening_card][story]concat=n=2:v=1:a=0[picture];"
        f"[1:a]aresample=48000,apad,atrim=duration={duration},volume=0.17,"
        f"afade=t=in:d=1.25,afade=t=out:st={duration - 2.5}:d=2.5[score];"
        f"[mission]adelay={int(SECONDS * 1000)}:all=1,asplit=2[sidechain][original];"
        "[score][sidechain]sidechaincompress=threshold=.035:ratio=5:attack=15:release=450[ducked];"
        "[original][ducked]amix=inputs=2:duration=first:normalize=0,alimiter=limit=.94:level=false:latency=1[audio]"
    )
    source = source.resolve()
    destination = destination.resolve()
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination.parent) as directory:
        work = Path(directory)
        output = work / destination.name
        frame_rate = manifest["FrameRate"]
        cards = card(work, "opening_card", quote, frame_rate)
        subprocess.run(
            [ffmpeg, "-v", "error", "-i", str(source), "-i", str(SCORE),
             "-filter_complex_threads", "3", "-filter_complex", cards + graph,
             "-map", "[picture]", "-map", "[audio]", *video_args, "-c:a", "aac",
             "-b:a", "256k", "-movflags", "+faststart", str(output)],
            cwd=work, check=True,
        )
        subprocess.run([ffmpeg, "-v", "error", "-i", str(output), "-f", "null", "-"], check=True)
        manifest["Duration"] = round(duration, 3)
        manifest["mp4_sha256"] = hashlib.sha256(output.read_bytes()).hexdigest()
        manifest["video_encoder"] = encoder_name
        manifest["cinematic_finish"] = "Proteus chase camera, shortened transfer, original radio and mixed main theme"
        manifest["approach_edit"] = {"opening_end": approach, "final_start": final}
        manifest["opening_quote"] = quote
        output.replace(destination)
        destination.with_suffix(".render.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {destination} ({duration:.2f}s)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--opening-end", type=float, required=True)
    parser.add_argument("--final-start", type=float, required=True)
    parser.add_argument("--ffmpeg")
    args = parser.parse_args()
    finish(args.source, args.destination, args.opening_end, args.final_start, encoder(args.ffmpeg))
