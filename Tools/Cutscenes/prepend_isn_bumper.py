"""Add the ISN news ident to a finished 1080p campaign intro."""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import subprocess
import wave
from pathlib import Path
from tempfile import TemporaryDirectory

from render_cutscenes import ROOT, encoder, select_video_encoder

BUMPER_AUDIO = ROOT / "ArtSource/Audio/ISN-Bumper-Short-On-Beat.wav"
BUMPER_ART = ROOT / "ArtSource/CAMPAIGNS/02/News-Transparent.png"
LOGO_FADE_SECONDS = 0.25


def prepend(source: Path, destination: Path, ffmpeg: str, video_encoder: str) -> None:
    if source.resolve() == destination.resolve():
        raise ValueError("Use a separate destination for the finished movie.")

    manifest = json.loads(source.with_suffix(".render.json").read_text(encoding="utf-8-sig"))
    if manifest.get("campaign") not in (2, 3, 4, 5) or "isn_bumper" in manifest:
        raise ValueError("Use a Campaign 2–5 introduction without an ISN bumper.")
    frame_rate = int(manifest["FrameRate"])
    with wave.open(str(BUMPER_AUDIO), "rb") as bumper:
        audio_seconds = bumper.getnframes() / bumper.getframerate()
    seconds = math.ceil((audio_seconds + LOGO_FADE_SECONDS) * frame_rate) / frame_rate
    encoder_name, encode = select_video_encoder(ffmpeg, video_encoder)
    duration = manifest["Duration"] + seconds
    graph = (
        "[0:v]format=rgba,scale=1440:-2:flags=lanczos,setsar=1,"
        f"fade=t=in:d=0.22:alpha=1,fade=t=out:st={seconds - LOGO_FADE_SECONDS}:d={LOGO_FADE_SECONDS}:alpha=1[logo];"
        f"[1:a]apad,atrim=duration={seconds},asetpts=PTS-STARTPTS,"
        "aformat=sample_rates=48000:channel_layouts=stereo[theme];"
        "[2:v]scale=1920:1080,setsar=1,setpts=PTS-STARTPTS,format=yuv420p,split[feature][opening];"
        f"[opening]trim=start_frame={frame_rate}:end_frame={frame_rate + 1},setpts=PTS-STARTPTS,"
        "crop=1440:810,scale=1920:1080:flags=lanczos,setsar=1,"
        f"eq=brightness=-0.055,tpad=stop_mode=clone:stop_duration={seconds},"
        f"trim=duration={seconds}[backdrop];"
        "[backdrop][logo]overlay=(W-w)/2:(H-h)/2:shortest=1[card];"
        "[2:a]aformat=sample_rates=48000:channel_layouts=stereo,asetpts=PTS-STARTPTS[narration];"
        "[card][theme][feature][narration]concat=n=2:v=1:a=1[video][audio]"
    )
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination.parent) as temp:
        output = Path(temp) / destination.name
        subprocess.run(
            [ffmpeg, "-v", "error", "-loop", "1", "-framerate", str(frame_rate),
             "-t", str(seconds), "-i", str(BUMPER_ART),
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
            "audio_duration": audio_seconds,
            "audio": BUMPER_AUDIO.relative_to(ROOT).as_posix(),
            "wav_sha256": hashlib.sha256(BUMPER_AUDIO.read_bytes()).hexdigest(),
            "art": BUMPER_ART.relative_to(ROOT).as_posix(),
            "art_sha256": hashlib.sha256(BUMPER_ART.read_bytes()).hexdigest(),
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
