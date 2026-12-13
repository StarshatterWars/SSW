"""Export original SSW cutscenes in an isolated editor-game process, then encode MP4."""
from __future__ import annotations
import argparse
import hashlib
import json
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def scenes():
    found = []
    for folder in sorted((ROOT / "Content/GameData/Campaigns").iterdir()):
        if not folder.name.isdigit():
            continue
        for source in sorted((folder / "Scenes").glob("*.json")):
            mission = json.loads(source.read_text(encoding="utf-8-sig"))
            scene = mission.get("scene")
            if scene and any(event.get("eventType") in {"BEGIN_SCENE", "END_SCENE"}
                             for event in mission.get("event", ())):
                found.append((int(folder.name), scene, source))
    return found


def encoder(explicit):
    if explicit:
        return str(Path(explicit).resolve())
    sys.path.insert(0, str(Path(__file__).parent / "_deps"))
    try:
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError as exc:
        raise SystemExit("Supply --ffmpeg PATH or install imageio-ffmpeg into Tools/Cutscenes/_deps") from exc


def select_video_encoder(ffmpeg, requested):
    hardware = ["-c:v", "h264_nvenc", "-preset", "p7", "-tune", "hq", "-rc", "vbr", "-cq", "18", "-b:v", "0", "-spatial-aq", "1", "-temporal-aq", "1"]
    if requested != "cpu":
        probe = subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "color=black:s=1920x1080:r=30", "-frames:v", "1", *hardware, "-f", "null", "-"], capture_output=True, text=True, timeout=20)
        if probe.returncode == 0:
            return "h264_nvenc", hardware
        if requested == "nvenc":
            raise SystemExit("NVIDIA video encoding could not initialize: " + probe.stderr[:500])
        print("NVIDIA video encoding unavailable; using CPU encoder.", flush=True)
    return "libx264", ["-c:v", "libx264", "-preset", "fast", "-crf", "18"]


def is_news_report(source, campaign, scene):
    if not 2 <= campaign <= 5:
        return False
    mission = json.loads(source.read_text(encoding="utf-8-sig"))
    return scene in {"01-News-Start", "01-Campaign-Start", "01-Operation-Nightfall"} or any(
        event.get("eventImage", "").casefold() == "news" or
        event.get("eventSound", "").casefold().startswith("news_")
        for event in mission.get("event", ())
    )


def assemble_cue_audio(ffmpeg, stems, output, cues, duration):
    """Place original sound assets against a fixed-frame capture's scene clock."""
    inputs = []
    filters = []
    voices = []
    for name, time in sorted(cues.items(), key=lambda item: item[1]):
        if not re.fullmatch(r"[\w-]+", name) or time >= duration:
            continue
        stem = stems / f"{name}.wav"
        if not stem.is_file():
            continue
        track = f"voice{len(voices)}"
        filters.append(f"[{len(voices)}:a]aformat=sample_rates=48000:channel_layouts=stereo,"
                       f"adelay={round(time * 1000)}:all=1[{track}]")
        inputs += ["-i", str(stem)]
        voices.append(f"[{track}]")
    if not voices:
        raise SystemExit("Fixed-frame capture has no matching audio stems.")
    filters.append("".join(voices) +
                   f"amix=inputs={len(voices)}:normalize=0:dropout_transition=0,apad,atrim=duration={duration}[audio]")
    subprocess.run([ffmpeg, "-v", "error", "-y", *inputs, "-filter_complex", ";".join(filters),
                    "-map", "[audio]", "-c:a", "pcm_s16le", str(output)], check=True)


def cinematic_filters(duration, scene, notices_suppressed=False):
    filters = "eq=contrast=1.035:brightness=0.003:saturation=1.025,vignette=angle=PI/9"
    if scene.casefold() == "03-blockade-broken":
        filters = (
            "eq=contrast=1.055:brightness=-0.008:gamma=1.035:saturation=0.96,"
            "colorbalance=rs=-0.012:gs=0.010:bs=0.025:pl=1,"
            "vignette=angle=PI/12,unsharp=5:5:0.20:5:5:0.0"
        )
    if scene.casefold()=="battleattract" and not notices_suppressed:
        filters = "delogo=x=24:y=88:w=470:h=108:show=0," + filters
    return filters + f",fade=t=in:st=0:d=0.65,fade=t=out:st={max(0,duration-0.75):.3f}:d=0.75"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--campaign", type=int, default=1)
    parser.add_argument("--scene", default="Intro")
    parser.add_argument("--finish-capture", type=Path, help="Re-encode an existing completed capture without running Unreal")
    parser.add_argument("--audio-stems", type=Path,
                        help="Capture at fixed frame intervals and mix matching WAVs at authored cue times")
    parser.add_argument("--unbranded", action="store_true", help="Export news reports before the ISN opening ident")
    parser.add_argument("--source", type=Path, help="Standalone scene outside campaign progression")
    parser.add_argument("--movie-output", type=Path)
    parser.add_argument("--output-dir", type=Path, help="Write the selected campaign folders below a review directory")
    parser.add_argument("--selection", type=Path, help="JSON rows containing campaign number and scene name or JSON filename stem")
    parser.add_argument("--input-revision", type=Path, help="Hash additional art inputs for --skip-existing")
    parser.add_argument("--user-dir", type=Path, help="Dedicated Unreal profile directory for sequential captures")
    parser.add_argument("--ue-arg", action="append", default=[], help="Extra Unreal switch; pass as --ue-arg=-Switch")
    parser.add_argument("--all", action="store_true")
    parser.add_argument("--skip-existing", action="store_true", help="Resume only exports from this renderer build and unchanged scene definition")
    parser.add_argument("--continue-on-error", action="store_true", help="Finish other scenes and report all failures")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--visible", action="store_true", help="Show the separate renderer window for debugging")
    parser.add_argument("--editor", default=r"C:\Program Files\Epic Games\UE_5.7\Engine\Binaries\Win64\UnrealEditor.exe")
    parser.add_argument("--ffmpeg")
    parser.add_argument("--video-encoder", choices=["auto", "cpu", "nvenc"], default="auto")
    parser.add_argument("--fps", type=int, choices=range(24, 61), default=30)
    parser.add_argument("--timeout", type=int, default=600)
    args = parser.parse_args()
    available = scenes()
    if args.list:
        for number, scene, _ in available:
            print(f"{number:02d}: {scene}")
        return
    chosen = available if args.all else [s for s in available if s[0] == args.campaign and s[1].casefold() == args.scene.casefold()]
    if args.selection:
        if args.all or args.source or args.movie_output:
            raise SystemExit("--selection requires campaign output directories and no --all or --source")
        index = {(n, key.casefold()):(n,scene,source) for n,scene,source in available
                 for key in (scene,source.stem)}
        try:
            chosen = list(dict.fromkeys(index[int(row[0]), row[1].casefold()]
                                        for row in json.loads(args.selection.read_text(encoding="utf-8-sig"))))
        except KeyError as error:
            raise SystemExit(f"Unknown scene in selection: {error}") from error
    if args.source:
        if args.all: raise SystemExit("--source cannot be combined with --all")
        chosen = [(args.campaign, args.scene, args.source.resolve())]
    if not chosen:
        raise SystemExit("Scene not found; use --list")
    ffmpeg = encoder(args.ffmpeg)
    args.selected_encoder, args.encoder_options = select_video_encoder(ffmpeg, args.video_encoder)
    print("Video encoder: " + args.selected_encoder, flush=True)
    module = ROOT / "Binaries/Win64/UnrealEditor-StarshatterWars.dll"
    revision = args.input_revision.read_bytes() if args.input_revision else b""
    if args.audio_stems:
        if not args.audio_stems.is_dir():
            raise SystemExit(f"Audio stem directory does not exist: {args.audio_stems}")
        revision += b"".join(hashlib.sha256(path.read_bytes()).digest()
                             for path in sorted(args.audio_stems.glob("*.wav")))
    build_hash = hashlib.sha256(module.read_bytes() + (ROOT / "Content/GameData/Ships/ships.json").read_bytes()
                                + Path(__file__).read_bytes() + revision).hexdigest()
    output_dir = args.output_dir.resolve() if args.output_dir else ROOT / "Content/Movies"
    results = []
    summary = output_dir / "export-summary.json" if args.output_dir else ROOT / "Saved/CutsceneRenders/export-summary.json"
    for number, scene, source in chosen:
        destination = args.movie_output or output_dir / f"Campaign{number:02d}" / (re.sub(r'[^\w. -]', '_', scene) + ".mp4")
        stamp = destination.with_suffix(".render.json")
        if args.skip_existing and destination.is_file() and stamp.is_file():
            record = json.loads(stamp.read_text(encoding="utf-8-sig"))
            if record.get("render_inputs_sha256") == build_hash and record.get("source_sha256") == hashlib.sha256(source.read_bytes()).hexdigest() and record.get("mp4_sha256") == hashlib.sha256(destination.read_bytes()).hexdigest():
                print(f"Verified existing Campaign {number:02d} / {scene}", flush=True)
                results.append({"campaign":number,"scene":scene,"status":"verified-existing"})
                continue
        try:
            render_scene(args, ffmpeg, number, scene, source, build_hash, destination)
            results.append({"campaign":number,"scene":scene,"status":"exported"})
        except (Exception, SystemExit) as error:
            results.append({"campaign":number,"scene":scene,"status":"failed","error":str(error)})
            print(f"FAILED Campaign {number:02d} / {scene}: {error}", flush=True)
            if not args.continue_on_error:
                summary.parent.mkdir(parents=True,exist_ok=True)
                summary.write_text(json.dumps(results,indent=2),encoding="utf-8")
                raise
        summary.parent.mkdir(parents=True,exist_ok=True)
        summary.write_text(json.dumps(results,indent=2),encoding="utf-8")
    summary.parent.mkdir(parents=True,exist_ok=True)
    summary.write_text(json.dumps(results,indent=2),encoding="utf-8")
    if any(item["status"]=="failed" for item in results):
        raise SystemExit(f"Some scenes failed; see {summary}")


def render_scene(args, ffmpeg, number, scene, source, build_hash, destination):
    source_hash = hashlib.sha256(source.read_bytes()).hexdigest()
    news_report = is_news_report(source, number, scene)
    safe = re.sub(r'[^\w. -]', '_', scene)
    run = args.finish_capture.resolve() if args.finish_capture else ROOT / "Saved/CutsceneRenders" / f"Campaign{number:02d}" / safe / time.strftime("%Y%m%d_%H%M%S")
    if not args.finish_capture: run.mkdir(parents=True, exist_ok=False)
    profile = args.user_dir.resolve() if args.user_dir else run / "Profile"
    command = [args.editor, str(ROOT / "StarshatterWars.uproject"), "-game", "-windowed", "-ResX=1920", "-ResY=1080", "-ForceRes", "-nosplash", "-DisableAllScreenMessages", "-SSWLogging", f"-SSWRenderScene={scene}", f"-SSWRenderCampaign={number}", f"-SSWRenderOutput={run.as_posix()}", f"-SSWRenderFPS={args.fps}", f"-UserDir={profile.as_posix()}/", "-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL", "-ini:Game:[/Script/StarshatterWars.SSWDiagnosticsSettings]:bRequirePlatformSignIn=False", f"-abslog={(run / 'render.log').as_posix()}"]
    command.extend(args.ue_arg)
    if args.audio_stems:
        command.append("-SSWRenderFixedFrames")
    capture_source = source if args.source else None
    if news_report and not args.finish_capture:
        # The full opening ident is applied during encoding. Suppress the
        # legacy in-scene copy only for video capture.
        mission = json.loads(source.read_text(encoding="utf-8-sig"))
        events = mission.get("event", [])
        without_ident = [event for event in events if event.get("eventImage", "").casefold() != "news"]
        if len(without_ident) != len(events):
            mission["event"] = without_ident
            capture_source = run / source.name
            capture_source.write_text(json.dumps(mission, indent=2) + "\n", encoding="utf-8")
    if capture_source:
        command.append(f"-SSWRenderSource={capture_source.as_posix()}")
    if not args.visible:
        command.append("-RenderOffscreen")
    if not args.finish_capture:
        print(f"Recording Campaign {number:02d} / {scene}", flush=True)
        with (run / "process.log").open("w", encoding="utf-8") as output:
            subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, timeout=args.timeout, check=True)
    else:
        print(f"Finishing existing capture {run}", flush=True)
    metadata_path = run / "capture.json"
    if not metadata_path.is_file():
        raise SystemExit(f"Renderer did not complete the original scene. Check {run / 'render.log'}")
    metadata = json.loads(metadata_path.read_text(encoding="utf-8-sig"))
    frames = sorted(run.glob("frame_*.png"))
    audio = run / "audio.wav"
    if metadata.get("FixedFrames"):
        if not args.audio_stems:
            raise SystemExit("Use --audio-stems to finish the fixed-frame capture.")
        assemble_cue_audio(ffmpeg, args.audio_stems, audio, metadata["CaptureCues"], metadata["Duration"])
    if len(frames) < args.fps or not audio.is_file() or audio.stat().st_size <= 44:
        raise SystemExit(f"Incomplete picture/audio capture: {run}")
    duration = float(metadata["Duration"])
    rate = int(metadata["FrameRate"])
    frame_numbers = [int(re.search(r'(\d+)\.png$', f.name)[1]) for f in frames]
    if metadata.get("FixedFrames") and frame_numbers != list(range(frame_numbers[0], frame_numbers[-1] + 1)):
        raise SystemExit(f"Fixed-frame output contains skipped frames: {run}")
    if metadata.get("FixedFrames"):
        picture = ["-framerate", str(rate), "-start_number", str(frame_numbers[0]),
                   "-i", str(run / "frame_%06d.png")]
    else:
        # Real-time capture may skip frame numbers. Preserve those elapsed times rather than speeding up the scene.
        lines = ["ffconcat version 1.0"]
        for index, frame in enumerate(frames):
            start = frame_numbers[index] / rate
            end = frame_numbers[index + 1] / rate if index + 1 < len(frames) else duration
            if start >= duration:
                break
            filename = frame.as_posix().replace("'", "'\\''")
            lines += [f"file '{filename}'", f"duration {max(1/rate, end-start):.9f}"]
        lines.append(f"file '{frames[-1].as_posix()}'")
        playlist = run / "frames.ffconcat"
        playlist.write_text("\n".join(lines) + "\n", encoding="utf-8")
        picture = ["-f", "concat", "-safe", "0", "-i", str(playlist)]
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = run / "encoded.mp4"
    logo = ROOT / "Content/UI/Campaigns/01/StarshatterWars.png"
    inputs, visual, video_map = [], ["-vf", cinematic_filters(duration, scene, metadata.get("ScreenMessagesSuppressed", False))], "0:v:0"
    if scene.casefold() == "intro" and logo.is_file():
        # Match the original authored closing artwork, without stale live HUD captions.
        # Imported UI PNGs can carry non-image padding after IEND. Preserve every
        # image chunk, but keep that padding out of the looping video decoder.
        image = logo.read_bytes()
        offset = 8
        while offset + 12 <= len(image):
            size = int.from_bytes(image[offset:offset+4], "big")
            tag = image[offset+4:offset+8]
            offset += size + 12
            if tag == b"IEND": break
        if offset > len(image) or tag != b"IEND": raise SystemExit("Closing card PNG is incomplete")
        card_image = run / "closing-card.png"
        card_image.write_bytes(image[:offset])
        inputs = ["-f", "image2", "-loop", "1", "-framerate", str(rate), "-i", str(card_image)]
        card_start = metadata.get("CaptureCues", {}).get("Title", max(0, duration - 13))
        # The carrier jumps 16 seconds from the end. Keep the burst in picture.
        graph = f"[0:v]{cinematic_filters(duration,scene)},fade=t=out:st={max(0,card_start-.7):.3f}:d=0.7[base];[2:v]scale=1920:1080,format=rgba,fade=t=in:st=0:d=1:alpha=1,setpts=PTS+{card_start:.3f}/TB[card];[base][card]overlay=0:0:enable='gte(t,{card_start:.3f})',fade=t=out:st={max(0,duration-.75):.3f}:d=0.75[finished]"
        visual = ["-filter_complex_threads", "2", "-filter_complex", graph]
        video_map = "[finished]"
    subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "warning", "-y", *picture, "-i", str(audio), *inputs, *visual, "-map", video_map, "-map", "1:a:0", "-af", f"afade=t=out:st={max(0,duration-0.75):.3f}:d=0.75", *args.encoder_options, "-pix_fmt", "yuv420p", "-r", str(rate), "-fps_mode", "cfr", "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", "-t", str(duration), "-stats_period", "2", "-progress", str(run / "encode-progress.txt"), str(temporary)], check=True)
    subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-i", str(temporary), "-f", "null", "-"], check=True)
    if args.finish_capture and destination.with_suffix(".render.json").is_file():
        original = json.loads(destination.with_suffix(".render.json").read_text(encoding="utf-8-sig"))
        if original.get("render_directory") == str(run):
            source_hash = original.get("source_sha256", source_hash)
            build_hash = original.get("render_inputs_sha256", build_hash)
    temporary.replace(destination)
    if scene.casefold()=="intro" and logo.is_file():
        metadata["clean_closing_card_sha256"]=hashlib.sha256(logo.read_bytes()).hexdigest()
    metadata.update({"cinematic_finish": "contrast, subtle vignette and fades", "video_encoder": args.selected_encoder, "render_inputs_sha256": build_hash, "campaign": number, "source_def": str(source), "source_sha256": source_hash, "mp4_sha256": hashlib.sha256(destination.read_bytes()).hexdigest(), "captured_frames": len(frames), "render_directory": str(run)})
    destination.with_suffix(".render.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")
    if news_report and not args.unbranded:
        from prepend_isn_bumper import prepend
        branded = run / "branded.mp4"
        prepend(destination, branded, ffmpeg, args.video_encoder)
        duration = json.loads(branded.with_suffix(".render.json").read_text(encoding="utf-8"))["Duration"]
        branded.replace(destination)
        branded.with_suffix(".render.json").replace(destination.with_suffix(".render.json"))
    print(f"Exported {destination} ({duration:.2f}s, {len(frames)} frames)", flush=True)

if __name__ == "__main__":
    main()
