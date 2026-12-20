# Orion Phase 7 acceptance record

## Closed on 19 December 2026

Build 20261219-094445Z, source commit 9f1fbee60, was published to the local signed launcher feed. The 131-file manifest version matched Build/Windows.zip.release.json and the receipt client hash matched the recorded flight executable.

The Win64 Development package passed 536 automated checks without warnings or skips, six native economy tests, the economy projection check and isolated launcher startup. Local evidence is under Saved/OrionQA in ChaseFull, ChaseReady.log, ChaseParity, ChaseStartup and WebsiteFinal1.

The recorded T1 Falcon sortie used the isolated launcher with D3D12 SM6 on the RTX 4090 Laptop GPU at 1280 x 720 output, 50% screen percentage and a 24 FPS cap. Peak GPU temperature was 55 C. Mateo's voice and face tracks started. The new ladder kit ran three loops in an 8.05 second board. The probe starts near the ladder. It selected all five waypoints in sequence and handed Delta 2 to autoland. Starboard touchdown and elevator positions both measured 259.37 m across the ship. The debrief awarded 100 points for safe recovery. The port lane was tested offline.

### Phase 7a follow-up

On 19 December, local Win64 client 20261219-124729Z passed 536 automated checks and a launcher flight using the prior test cook. In Saved/OrionQA/RTB9Flight the T1 Falcon held roughly 251.9 m/s at 70.02% throttle through the autoland turn. The earlier waypoint 5 slowdown briefly reached 242 m/s before settling. Recovery frames 542 through 560 show the chase view following the fighter through the shutter. The sortie completed all five waypoints and docked safely for 100 points. These fixes postdate the Phase 7 launcher release.

- Check other airframes, maintenance hatches, the full walking route and cockpit visuals separately. This capped recording does not measure the 60 FPS target.

## Prior deck measurements

Latest focused 1920 x 1080 probe per deck in Saved/OrionQA with 100% screen percentage requested. The game logged the output resolution. Each row combines the measured windows in that run, counting frames at or below 1000/60 ms. These short samples predate the shared ladder work and cover selected areas only.

| Deck | Run | Windows | Frames | Within budget (%) | Worst window p95 (ms) |
|---|---|---:|---:|---:|---:|
| 1 | Trim1 | 2 | 565 | 97.35 | 15.72 |
| 2 | Trim2 | 3 | 2149 | 99.49 | 15.4 |
| 3 | E3 | 2 | 538 | 95.72 | 16.56 |
| 4 | E4 | 2 | 570 | 98.42 | 15.79 |
| 5 | Trim5 | 2 | 574 | 99.83 | 14.72 |
| 6 | E6 | 2 | 574 | 99.65 | 14.71 |
| 7 | E7 | 2 | 574 | 100.0 | 14.68 |
| 8 | E8 | 2 | 561 | 96.61 | 16.11 |
| 9 | E9 | 2 | 565 | 96.81 | 15.68 |
| 10 | E10 | 2 | 574 | 99.48 | 14.78 |
| 11 | E11 | 3 | 861 | 99.77 | 14.93 |
| 12 | E12 | 2 | 574 | 99.83 | 14.69 |
| 13 | E13 | 6 | 1722 | 99.65 | 14.73 |
| 14 | Trim14 | 2 | 574 | 100.0 | 14.81 |

## Offline verification on 19 December 2026

Win64 Development Editor build `20261219-070613Z` succeeded with compiler warnings. The 28 wall textures were reimported and reopened. All 3840 x 2160 sources matched the saved import paths and source hashes. The assets use the World group with streaming allowed. Directory validation covered 181 images, 467 rooms, 600 locations and 111 sections. The earlier 34 timed walk windows passed the walk checker.

The bridge clearance check tested the individual triangles of the multi-deck weld where they could intersect the bridge or its windows. The lane and 28 window checks found no obstructions. Material inspection covered 353 interfaces and 297 parents with no empty slots or outstanding usage changes. Isolated editor traces passed 437 of 437 floor samples on Deck 12 and 363 of 363 on Deck 13, including separate checks for required openings.

All 535 distinct editor tests passed across three reports. The NullRHI run had 521 clean passes, five warnings and nine failures. The 14 exceptions ran again on D3D12 WARP with SM5, with 13 clean passes. The Intel replay test then passed with Electra CPU output enabled for that process. Earlier attempts hit an editor analytics crash and an SM6 WARP driver crash. The successful runs used the release script's analytics privacy switch and software rendering. No game runtime settings changed. Report paths under `Saved/OrionQA/Offline7` are `Tests/index.json`, `Warp2/index.json`, `ReplayCPU/index.json`, `Reload2.log` and `WalkAudit.txt`.

The default hardware rendering and video decoding paths remain unverified on this build. No client, cook or deployment was run.

## Earlier T1 packaged flight

Win64 Development 20261219-070613Z passed the isolated launcher sortie on 19 December 2026. With SSW_ORION_REVIEW=sortie and SSW_ORION_COOLED=1 the package probe requested D3D12 SM6 on adapter 0. The client confirmed the RTX 4090 Laptop GPU, SM6, 24 FPS cap and 50% internal resolution at 1280 x 720. The external temperature monitor measured a peak of 55 C. This run measures functionality only.

Saved/OrionQA/BridgeRun1/client.log records Mateo's audio and facial track, native climb, boarding, launch, ordered waypoint selections 1 through 5, automatic landing handoff, safe docking and a visible SUCCESS debrief for 100 points. Screenshots under IsolatedUser/Saved/Logs show the pilot on the ladder, the tug and the closing shutter. No obvious elbow spikes appear in the four climb frames. The probe positions the pilot near the ladder and does not test the walk from the briefing room.

The boarding frame at 50 seconds is nearly black. The next sample at 55 seconds shows the external launch view. Check the transition and cockpit separately. The recovery camera loses sight of the fighter behind the shutter, so verify full clearance from inside the bay. Still images cannot establish lip timing. Keep the website recording on hold pending visual review.

Main Engineering and its Deck 10 catwalk belong to Phase 7a.

## Windows 20261219-134631Z

The staged launcher run in Saved/OrionQA/BoardingMovie used the three-loop climb from Traversal Climb set 1. The helmet stayed aligned through the 96 inspected loop frames at 24 fps. The elbow spikes did not recur in those frames. See OrionLadders.md for the remaining measured shoulder stretch.

Waypoint selections ran from 1 through 5. One-second samples on the initial return showed 382.22 m/s settling to 250.30 m/s at 69.91% throttle. The external camera kept the fighter in view along the recovery centerline. Mission 101 reported safe docking, 5/5 and 100 points. The capture used a 24 fps cap with a peak GPU reading of 55 C. It does not establish 60 fps performance, a continuous walk from the briefing room or coverage of all pilot outfits.

### Main Engineering installed walkthrough, 20 December 2026

All 131 files in C:/SSW matched signed launcher release 20261219-194235Z. Four separate launcher QA runs reached their final checkpoints. The isolated SM6 client used the RTX 4090 Laptop GPU with one run at a time, at least 120 seconds of cooling, start at or below 49 C and stop at 59 C.

| Saved/OrionQA run | Route | FPS | p95 ms | Frames within 16.67 ms | Peak GPU C |
|---|---|---:|---:|---:|---:|
| EngInstalled01 | Upper | 69.54 | 16.72 | 207/218 | 55 |
| EngInstalled02 | Lower | 58.77 | 19.07 | 79/184 | 56 |
| EngInstalled03 | Upper | 70.93 | 15.80 | 216/222 | 55 |
| EngInstalled04 | Lower | 52.32 | 24.63 | 16/164 | 58 |

The two routes together cover Deck 10 through Deck 14. Each sampled a single 3.5-second movement at 1920 x 1080 and 100% screen percentage capped at 72 FPS, excluding the first 0.35 seconds. No unfocused samples were reported. The remainder ran at 15 FPS and 58% scale for inspection. Sustained and individual deck performance remain unverified.

Both samples on the lower stair approach missed the 95% target. Five generator-room materials fell back to default in the packaged client. Their instancing flags were repaired in 9f9fc6ac3 after packaging. Profile the lower approach on a new package before attributing the slowdown to materials.

### Main Engineering optimization, 20 December 2026

The launcher ran isolated development executables against the published 20261219-194235Z content. The 1080p, 72 FPS limit, 3.5-second sample window and thermal rules above were unchanged. Each walk finished with zero unfocused samples. No game installation was replaced.

| Saved/OrionQA | Change tested | FPS | p95 ms | Within budget | GPU peak |
|---|---|---:|---:|---:|---:|
| EngPerf01 | Lower, enclosed lighting and local fixture bounds | 71.71 | 14.86 | 224/225 | 54 C |
| EngPerf02 | Lower, full duty and wider landing sources | 71.94 | 14.94 | 223/226 | 53 C |
| EngPerf03 | Upper, same full-duty build | 72.21 | 14.85 | 225/226 | 54 C |
| EngPerf04 | Upper, early fixture rejection and bilateral pilot foot IK | 72.15 | 14.71 | 226/227 | 55 C |

These short samples cleared 95%. They predate the final material pass. The installed build remains the baseline until repackaged. The existing corridor path also suppresses distant lights and pauses eligible background terrain generation. The measurements establish the combined effect, not each contribution.

EngColour02 ran through the launcher in offscreen editor game mode with SSW_ENGINEERING_TURNS=1. This steers a gentle curve between the machinery banks. Over 140 turning contacts with weight above .9 and a nontrivial correction, accumulated horizontal ankle-to-anchor distance was 772.4 cm before IK and 2.7 cm after IK. This measures a selected subset of animation poses and does not measure toe slip or prove the look of every gait.

Regenerate OrionSurfaceFinish.py before refreshing OrionMainEngineering.py with -FitEngineering -RefreshEngineering. The finish script restores original pipeline and Fenris tread material slots, keeps deck stripes and supplies the lit enamel for structural guards. Never overwrite the deck-band materials to change the enamel.

EngColour03 completed the lower walk through Deck 14. The surface audit covered 19,379 corridor panels with deck stripes retained. After the walk, the reactor tank and glass tube materials were rebuilt for instancing. Six empty slots on four plant meshes received Orion overrides. A fresh UE commandlet reload of 23 engineering batches found 24 distinct finishes, no empty or grid slots and no missing instancing flags. Packaged visuals and sustained FPS across all decks remain unverified.

## Phase 7a checkpoint, 20 December 2026

The launcher published Win64 20261220-115402Z from bdb6b258a. The 131-file manifest, release receipt and packaged executable agree. The release included clear visors and blue deck-handler tug drivers. All 536 automation tests passed without warnings, along with six native tests, economy projection and isolated startup. The staging marker was missing after publication. The pipeline preserved the folder and returned a cleanup error. Commit 82948b865 separates cleanup warnings from publication failure.

The first launcher Deck 1 run waited for foreground focus and reached the 59°C guard before collecting any timed samples. It contributes no FPS result. See Saved/OrionQA/Release7a-20261220-115402Z-1. Require 95% of focused walking frames at or below 1000/60 ms per deck at native 1920 × 1080. Keep the engineering stairs, gallery, live maintenance hatch, boarding, copilot audio and seated crew transitions on the visual checklist.

Editor 20261220-120102Z, committed as 5880893a9, passed all 22 focused NullRHI checks without warnings. See Saved/OrionQA/TestContract7a01. The checks cover the ladder kit and route, fighter attachments, T3 Stormhawk boarding, chapter routes for the Alliance (2–5), Marakan (3–5) and Dantari (2), plus salvage and bounty returns for all three. Test fixtures move the craft and simulate combat events. They do not validate flight controls, recordings, physical docking or UI layout. The contract changes need a later package.

See [flight, terrain and contract findings](PlanetAndContractReview.md) for the related comparisons.
