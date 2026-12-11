Offline cutscene export

Run from D:\SSW:
  python Tools\Cutscenes\render_cutscenes.py --campaign 1 --scene Intro
  python Tools\Cutscenes\render_cutscenes.py --list
  python Tools\Cutscenes\render_cutscenes.py --all --skip-existing --continue-on-error

Requires the built StarshatterWarsEditor module and the installed Unreal Editor.
The exporter launches an isolated offscreen game process, plays the original
campaign scene and records its picture and master audio. It does not use or
change the player's normal save. Output is a 1920x1080 H.264/AAC MP4 under
Content\Movies\CampaignXX. Intel replays these files; briefing rehearsal remains
interactive 3D. Export videos before packaging so they are staged with the game.

Each MP4 is decoded for verification before publishing. Its .render.json records
the source definition hash, video hash, duration, frame count and capture folder.
Intermediate PNGs and WAV are kept in Saved\CutsceneRenders for inspection.
--visible shows the separate renderer for troubleshooting.

The first validated export is Campaign01\Intro. Other scenes must be exported
and visually checked before claiming their Intel replay is available.

Batch exports write Saved/CutsceneRenders/export-summary.json. Failures are
reported individually and cause a nonzero final exit code. Resume validates the
video hash, scene definition hash and combined renderer/ship-catalog hash;
omit --skip-existing to force regeneration after other visual asset changes.
The encoder uses H.264 CRF 18, fast preset, AAC 192 kbit/s and web fast-start.

The exporter probes the NVIDIA H.264 encoder and uses it when available, with
quality target 18 and the high-quality preset. Otherwise it uses CPU H.264 CRF18.
Use --video-encoder cpu or --video-encoder nvenc to select explicitly.
Per-scene encode-progress.txt records encoding progress.

For a finished Campaign 02 to 05 intro, add the ISN title and its music:
  python Tools\Cutscenes\prepend_isn_bumper.py unbranded.mp4 finished.mp4
The input movie needs its .render.json sidecar. The title uses
ArtSource/CAMPAIGNS/02/News.PNG and plays before the intro narration.
ISN-News-Bumper.wav is adapted from Mini News Jingle by code_box (CC0 1.0).
https://freesound.org/people/code_box/sounds/670625/

2026-11-18 finishing pass: full-frame gentle contrast, subtle vignette and fades.
News/documentary clips get a small bottom-right ISN watermark. Intro and the menu
battle clip are unbranded. Existing MP4s change only after successful new capture,
encoding and full decode validation. Remaining campaign exports stay on hold for
the user cook/package break. --source and --movie-output support isolated menu
clips without adding them to campaign progression.
