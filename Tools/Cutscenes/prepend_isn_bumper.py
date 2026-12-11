"""Add the ISN news ident to a finished 1080p campaign intro."""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

from render_cutscenes import ROOT, encoder, select_video_encoder

BUMPER_AUDIO = ROOT / "ArtSource/Audio/Cinematics/ISN-News-Bumper.wav"
BUMPER_SECONDS = 5.3
SOURCE = "https://freesound.org/people/code_box/sounds/670625/"


def prepend(source: Path, destination: Path, ffmpeg: str, video_encoder: str) -> None:
    if source.resolve() == destination.resolve():
        raise ValueError("Use a separate destination for the finished movie.")

    manifest = json.loads(source.with_suffix(".render.json").read_text(encoding="utf-8-sig"))
    if manifest.get("campaign") not in (2, 3, 4, 5) or "isn_bumper" in manifest:
        raise ValueError("Use a Campaign 2–5 introduction without an ISN bumper.")
    frame_rate = int(manifest["FrameRate"])
    seconds = round(BUMPER_SECONDS * frame_rate) / frame_rate
    encoder_name, encode = select_video_encoder(ffmpeg, video_encoder)
    duration = manifest["Duration"] + seconds
    font = r"C\:/Windows/Fonts/arialbd.ttf"
    graph = (
        "[0:v]setsar=1,"
        "drawbox=x=584:y=333:w=752:h=414:color=0x356780:t=2,"
        "drawbox=x=749:y=579:w=422:h=2:color=0x54B4D8:t=fill,"
        f"drawtext=fontfile='{font}':text=ISN:fontsize=208:fontcolor=0xE4F2FA:x=(w-tw)/2:y=380,"
        f"drawtext=fontfile='{font}':text=NEWS CENTER:fontsize=37:fontcolor=0xA5D7E8:x=(w-tw)/2:y=641,"
        f"fade=t=in:d=0.22,fade=t=out:st={seconds - 0.25}:d=0.25,format=yuv420p[card];"
        f"[1:a]apad,atrim=duration={seconds},asetpts=PTS-STARTPTS,"
        "aformat=sample_rates=48000:channel_layouts=stereo[theme];"
        "[2:v]scale=1920:1080,setsar=1,setpts=PTS-STARTPTS,format=yuv420p[feature];"
        "[2:a]aformat=sample_rates=48000:channel_layouts=stereo,asetpts=PTS-STARTPTS[narration];"
        "[card][theme][feature][narration]concat=n=2:v=1:a=1[video][audio]"
    )
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination.parent) as temp:
        output = Path(temp) / destination.name
        subprocess.run(
            [ffmpeg, "-v", "error", "-f", "lavfi", "-i",
             f"color=c=0x0A1524:s=1920x1080:r={frame_rate}:d={seconds}",
             "-i", str(BUMPER_AUDIO), "-i", str(source),
             "-filter_complex_threads", "3", "-filter_complex", graph,
             "-map", "[video]", "-map", "[audio]", *encode, "-c:a", "aac",
             "-b:a", "256k", "-movflags", "+faststart", str(output)],
            check=True,
        )
        subprocess.run([ffmpeg, "-v", "error", "-i", str(output), "-f", "null", "-"], check=True)
        manifest["Duration"] = round(duration, 3)
        manifest["mp4_sha256"] = hashlib.sha256(output.read_bytes()).hexdigest()
        manifest["video_encoder"] = encoder_name
        manifest["isn_bumper"] = {
            "duration": seconds,
            "track": "Mini News Jingle",
            "artist": "code_box",
            "source": SOURCE,
            "license": "CC0-1.0",
            "wav_sha256": hashlib.sha256(BUMPER_AUDIO.read_bytes()).hexdigest(),
        }
        output.replace(destination)
        destination.with_suffix(".render.json").write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8",
        )
    print(f"Wrote {destination} ({duration:.2f}s)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--ffmpeg")
    parser.add_argument("--video-encoder", choices=["auto", "cpu", "nvenc"], default="auto")
    args = parser.parse_args()
    prepend(args.source, args.destination, encoder(args.ffmpeg), args.video_encoder)
