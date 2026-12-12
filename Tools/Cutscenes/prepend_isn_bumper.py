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

from cinematic_quote_cards import campaign_title, card, card_duration, load_quote
from render_cutscenes import ROOT, encoder, select_video_encoder

BUMPER_AUDIO = ROOT / "ArtSource/Audio/ISN-Bumper-Short-On-Beat.wav"
BUMPER_ART = ROOT / "ArtSource/CAMPAIGNS/02/News-Transparent.png"
LOGO_FADE_SECONDS = 0.25
ISN_BACKDROP = "0x0b1420"
BUG_CROP = "1432:618:60:152"


def report_program(start: float, end: float) -> str:
    return f"gte(t,{start:.6f})*lt(t,{end:.6f})"


def bumper_art(source: str, seconds: float) -> str:
    """Derive the corner bug from the top two lines of the same wordmark."""
    return (
        f"[{source}]format=rgba,split[ident_art][bug_art];"
        "[ident_art]scale=940:-2:flags=lanczos,setsar=1,"
        f"fade=t=in:d=0.22:alpha=1,fade=t=out:st={seconds - LOGO_FADE_SECONDS}:d={LOGO_FADE_SECONDS}:alpha=1[logo];"
        f"[bug_art]crop={BUG_CROP},scale=98:-2:flags=lanczos,setsar=1[bug];"
    )


def overlay_bug(picture: str, output: str, start: float, end: float) -> str:
    return f"[{picture}][bug]overlay=x=62+(125-w)/2:y=H-58-h/2:enable='{report_program(start, end)}'[{output}]"


def broadcast_filters(work: Path, headline: str, start: float, end: float) -> str:
    """Keep the station identity and headline clear of the caption area."""
    (work / "headline.txt").write_text(headline, encoding="utf-8")
    bold = "fontfile='C\\:/Windows/Fonts/segoeuib.ttf'"
    regular = "fontfile='C\\:/Windows/Fonts/segoeui.ttf'"
    on_air = f"enable='{report_program(start, end)}'"
    lead = f"enable='gte(t,{start + 0.65:.6f})*lt(t,{min(start + 5.65, end):.6f})'"
    return ",".join((
        f"drawbox=x=62:y=ih-80:w=125:h=44:color=0x10243a:t=fill:{on_air}",
        f"drawbox=x=62:y=ih-80:w=125:h=2:color=0x789fbc:t=fill:{on_air}",
        f"drawbox=x=62:y=846:w=548:h=81:color=0x10243a@0.92:t=fill:{lead}",
        f"drawbox=x=62:y=846:w=4:h=81:color=0x789fbc:t=fill:{lead}",
        f"drawtext={regular}:text=ISN NETWORK UPDATE:fontsize=19:fontcolor=0xaecfe6:x=83:y=855:{lead}",
        f"drawtext={bold}:textfile=headline.txt:expansion=none:fontsize=31:fontcolor=white:x=83:y=882:{lead}",
    ))


def report_headline(manifest: dict) -> str:
    if manifest["Scene"] == "03-Blockade-Broken":
        return "Trellis blockade broken"
    return campaign_title(manifest["campaign"])


def replace_bumper(source: Path, destination: Path, ffmpeg: str, video_encoder: str,
                   report_video: Path | None = None, replace_seconds: float | None = None) -> None:
    """Refresh an existing broadcast while retaining its mixed audio and edit timing."""
    source, destination = source.resolve(), destination.resolve()
    if source == destination:
        raise ValueError("Use a separate destination for the finished movie.")
    manifest = json.loads(source.with_suffix(".render.json").read_text(encoding="utf-8-sig"))
    bumper = manifest["isn_bumper"]
    if hashlib.sha256(source.read_bytes()).hexdigest() != manifest["mp4_sha256"]:
        raise ValueError(f"Movie and manifest disagree for {source}.")
    rate = int(manifest["FrameRate"])
    start = round(float(bumper.get("start", 0)) * rate)
    frames = round(bumper["duration"] * rate)
    ident_end = (start + frames) / rate
    opening = manifest.get("opening_quote")
    report_start = ident_end + (card_duration(opening) if opening and not manifest.get("campaign_title") else 0)
    closing = manifest.get("closing_quote")
    end = manifest["Duration"] - (card_duration(closing) if closing else 0)
    seconds = frames / rate
    encoder_name, encode = select_video_encoder(ffmpeg, video_encoder)
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination.parent) as temp:
        work = Path(temp)
        output = work / destination.name
        filters = broadcast_filters(work, report_headline(manifest), report_start, end - 0.75)
        if manifest.get("isn_corner_bug") != "lower left" and (replace_seconds or not report_video):
            # Earlier renders baked a right-hand text bug into the report picture.
            cleanup_start = report_start + (replace_seconds or 0) - (0.35 if replace_seconds else 0)
            filters = (
                "delogo=x=1755:y=998:w=129:h=48:"
                f"enable='{report_program(cleanup_start, end)}'," + filters
            )
        extra_inputs, plate, picture = [], "", "0:v"
        if report_video:
            extra_inputs = ["-i", str(report_video.resolve())]
            shot_end = min(report_start + replace_seconds, end) if replace_seconds else end
            shot = "[2:v]format=rgba"
            if replace_seconds:
                shot += f",fade=t=out:st={max(0, replace_seconds - 0.35):.6f}:d=0.35:alpha=1"
            plate = (
                f"{shot},setpts=PTS-STARTPTS+{report_start:.8f}/TB[replacement];"
                f"[0:v][replacement]overlay=eof_action=pass:enable='{report_program(report_start, shot_end)}'[plate];"
            )
            picture = "plate"
        graph = (
            plate + bumper_art("1:v", seconds)
            + f"color=c={ISN_BACKDROP}:s=1920x1080:r={rate}:d={seconds}[backdrop];"
            f"[backdrop][logo]overlay=(W-w)/2:(H-h)/2:shortest=1,setpts=PTS+{start}/{rate}/TB[card];"
            f"[{picture}][card]overlay=eof_action=pass:enable='gte(n,{start})*lt(n,{start + frames})',{filters}[program];"
            + overlay_bug("program", "video", report_start, end - 0.75)
        )
        subprocess.run(
            [ffmpeg, "-v", "error", "-i", str(source), "-loop", "1", "-framerate", str(rate),
             "-t", str(seconds), "-i", str(BUMPER_ART), *extra_inputs, "-filter_complex_threads", "3",
             "-filter_complex", graph, "-map", "[video]", "-map", "0:a:0",
             *encode, "-c:a", "copy", "-movflags", "+faststart", str(output)],
            cwd=work, check=True,
        )
        subprocess.run([ffmpeg, "-v", "error", "-i", str(output), "-f", "null", "-"], check=True)
        bumper["art_sha256"] = hashlib.sha256(BUMPER_ART.read_bytes()).hexdigest()
        bumper["appearance"] = "Transparent stamped-metal wordmark on matte navy"
        manifest["isn_corner_bug"] = "lower left"
        manifest["broadcast_finish"] = report_headline(manifest)
        if report_video:
            manifest["replacement_picture"] = {
                "sha256": hashlib.sha256(report_video.read_bytes()).hexdigest(),
                "seconds": replace_seconds,
            }
        manifest["mp4_sha256"] = hashlib.sha256(output.read_bytes()).hexdigest()
        manifest["video_encoder"] = encoder_name
        output.replace(destination)
        destination.with_suffix(".render.json").write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8",
        )
    print(f"Refinished {destination}", flush=True)


def prepend(source: Path, destination: Path, ffmpeg: str, video_encoder: str) -> None:
    if source.resolve() == destination.resolve():
        raise ValueError("Use a separate destination for the finished movie.")

    manifest = json.loads(source.with_suffix(".render.json").read_text(encoding="utf-8-sig"))
    if manifest.get("campaign") not in (2, 3, 4, 5) or "isn_bumper" in manifest:
        raise ValueError("Use a Campaign 2–5 report without an ISN bumper.")
    try:
        quote = load_quote(manifest["campaign"], manifest["Scene"])
    except (FileNotFoundError, KeyError):
        quote = None
    frame_rate = int(manifest["FrameRate"])
    with wave.open(str(BUMPER_AUDIO), "rb") as bumper:
        audio_seconds = bumper.getnframes() / bumper.getframerate()
    seconds = math.ceil((audio_seconds + LOGO_FADE_SECONDS) * frame_rate) / frame_rate
    encoder_name, encode = select_video_encoder(ffmpeg, video_encoder)
    opening = quote.get("opening", quote if "quote" in quote else None) if quote else None
    closing = quote.get("closing") if quote else None
    title = campaign_title(manifest["campaign"]) if quote and quote.get("show_campaign_title") else None
    duration = manifest["Duration"] + seconds
    graph = (
        bumper_art("0:v", seconds)
        + f"[1:a]apad,atrim=duration={seconds},asetpts=PTS-STARTPTS,"
        "aformat=sample_rates=48000:channel_layouts=stereo[theme];"
        "[2:v]scale=1920:1080,setsar=1,setpts=PTS-STARTPTS,format=yuv420p[feature];"
        f"color=c={ISN_BACKDROP}:s=1920x1080:r={frame_rate}:d={seconds}[backdrop];"
        "[backdrop][logo]overlay=(W-w)/2:(H-h)/2:shortest=1[card];"
        "[2:a]aformat=sample_rates=48000:channel_layouts=stereo,asetpts=PTS-STARTPTS[narration];"
    )
    source = source.resolve()
    destination = destination.resolve()
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination.parent) as temp:
        work = Path(temp)
        output = work / destination.name
        segments = [] if title else ["[card][theme]"]
        for name, quotation in (("opening_quote", opening), ("closing_quote", closing)):
            if name == "closing_quote":
                if title:
                    segments.append("[card][theme]")
                segments.append("[feature][narration]")
            if quotation is None:
                continue
            card_title = title if name == "opening_quote" else None
            quote_seconds = card_duration(quotation, card_title)
            graph += card(work, name, quotation, frame_rate, card_title)
            graph += f"anullsrc=r=48000:cl=stereo:d={quote_seconds}[{name}_audio];"
            segments.append(f"[{name}][{name}_audio]")
            duration += quote_seconds
        filters = broadcast_filters(work, report_headline(manifest), 0, manifest["Duration"] - 0.75)
        graph = graph.replace("format=yuv420p[feature];", f"format=yuv420p,{filters}[program];")
        graph += overlay_bug("program", "feature", 0, manifest["Duration"] - 0.75) + ";"
        graph += "".join(segments) + f"concat=n={len(segments)}:v=1:a=1[video][audio]"
        subprocess.run(
            [ffmpeg, "-v", "error", "-loop", "1", "-framerate", str(frame_rate),
             "-t", str(seconds), "-i", str(BUMPER_ART),
             "-i", str(BUMPER_AUDIO), "-i", str(source),
             "-filter_complex_threads", "3", "-filter_complex", graph,
             "-map", "[video]", "-map", "[audio]", *encode, "-c:a", "aac",
             "-b:a", "256k", "-movflags", "+faststart", str(output)],
            cwd=work, check=True,
        )
        subprocess.run([ffmpeg, "-v", "error", "-i", str(output), "-f", "null", "-"], check=True)
        manifest["Duration"] = round(duration, 3)
        manifest["mp4_sha256"] = hashlib.sha256(output.read_bytes()).hexdigest()
        manifest["video_encoder"] = encoder_name
        manifest["isn_corner_bug"] = "lower left"
        manifest["broadcast_finish"] = report_headline(manifest)
        if title:
            manifest["campaign_title"] = {"text": title, "duration": card_duration(opening, title)}
        if opening:
            manifest["opening_quote"] = opening
        if closing:
            manifest["closing_quote"] = closing
        manifest["isn_bumper"] = {
            "duration": seconds,
            "appearance": "Transparent stamped-metal wordmark on matte navy",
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


def bookend_report(source: Path, destination: Path, ffmpeg: str, video_encoder: str) -> None:
    """Add the cards around an already graded and branded report."""
    source = source.resolve()
    destination = destination.resolve()
    if source == destination:
        raise ValueError("Use a separate destination for the finished movie.")
    manifest = json.loads(source.with_suffix(".render.json").read_text(encoding="utf-8-sig"))
    if "isn_bumper" not in manifest or "opening_quote" in manifest or "closing_quote" in manifest:
        raise ValueError("Use a finished ISN report without quote cards.")
    quote = load_quote(manifest["campaign"], manifest["Scene"])
    if not quote.get("show_campaign_title"):
        raise ValueError("This report has no campaign title card configured.")
    title = campaign_title(manifest["campaign"])
    opening, closing = quote["opening"], quote["closing"]
    opening_seconds = card_duration(opening, title)
    closing_seconds = card_duration(closing)
    frame_rate = int(manifest["FrameRate"])
    encoder_name, encode = select_video_encoder(ffmpeg, video_encoder)
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination.parent) as temp:
        work = Path(temp)
        output = work / destination.name
        graph = card(work, "opening_quote", opening, frame_rate, title)
        graph += card(work, "closing_quote", closing, frame_rate)
        graph += (
            f"anullsrc=r=48000:cl=stereo:d={opening_seconds}[opening_audio];"
            f"anullsrc=r=48000:cl=stereo:d={closing_seconds}[closing_audio];"
            "[0:v]setsar=1,setpts=PTS-STARTPTS,format=yuv420p[report];"
            "[0:a]aformat=sample_rates=48000:channel_layouts=stereo,asetpts=PTS-STARTPTS[narration];"
            "[opening_quote][opening_audio][report][narration][closing_quote][closing_audio]"
            "concat=n=3:v=1:a=1[video][audio]"
        )
        subprocess.run(
            [ffmpeg, "-v", "error", "-i", str(source), "-filter_complex_threads", "3",
             "-filter_complex", graph, "-map", "[video]", "-map", "[audio]",
             *encode, "-c:a", "aac", "-b:a", "256k", "-movflags", "+faststart", str(output)],
            cwd=work, check=True,
        )
        subprocess.run([ffmpeg, "-v", "error", "-i", str(output), "-f", "null", "-"], check=True)
        manifest["Duration"] = round(manifest["Duration"] + opening_seconds + closing_seconds, 3)
        manifest["campaign_title"] = {"text": title, "duration": opening_seconds}
        manifest["opening_quote"] = opening
        manifest["closing_quote"] = closing
        manifest["isn_bumper"]["start"] = opening_seconds
        manifest["mp4_sha256"] = hashlib.sha256(output.read_bytes()).hexdigest()
        manifest["video_encoder"] = encoder_name
        output.replace(destination)
        destination.with_suffix(".render.json").write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8",
        )
    print(f"Wrote {destination} ({manifest['Duration']:.2f}s)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--ffmpeg")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--refresh-broadcast", action="store_true",
                       help="Replace the existing ident and broadcast graphics, preserving audio and timing")
    modes.add_argument("--bookend-existing", action="store_true",
                        help="Wrap an already branded report with its campaign title and quotes.")
    parser.add_argument("--report-video", type=Path, help="Replace the report picture while retaining the original audio")
    parser.add_argument("--replace-seconds", type=float, help="Replace only the opening seconds of report picture")
    parser.add_argument("--video-encoder", choices=["auto", "cpu", "nvenc"], default="auto")
    args = parser.parse_args()
    action = prepend
    if args.bookend_existing:
        action = bookend_report
    if args.report_video and not args.refresh_broadcast:
        parser.error("--report-video requires --refresh-broadcast")
    if args.replace_seconds is not None and (not args.report_video or args.replace_seconds <= 0):
        parser.error("--replace-seconds requires --report-video and a positive duration")
    if args.refresh_broadcast:
        replace_bumper(args.source, args.destination, encoder(args.ffmpeg), args.video_encoder,
                       args.report_video, args.replace_seconds)
    else:
        action(args.source, args.destination, encoder(args.ffmpeg), args.video_encoder)
