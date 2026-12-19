# Orion Phase 7 acceptance record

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

## Flight acceptance still open

CatFlight1 recorded boarding, launch and automatic selection of the first two waypoints before the unexpected Windows shutdown. Qual1 reached automatic landing with no confirmed docking in its final logged sample. Neither run confirms a completed debrief.

After offline-only testing is lifted, use the launcher to verify the updated pilot elbows, leg clearance, cockpit handoff and ladder removal. Complete the authored route, check the recovery shutter and tug clearance, and confirm the final message and debrief. Test one run at a time with cooling breaks. Keep the website recording on hold until the sequence passes.

Main Engineering and its Deck 10 catwalk belong to Phase 7a.
