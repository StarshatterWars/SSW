# Stage 8 â€” Ground base build-out

Release reviewed 27 December 2026. Scope follows Launcher/roadmap.json. A checked automation item records the specified test only.

## Released and verified

- [x] Publish Windows 20261227-062949Z and launcher 1.0.44. All 581 Unreal tests passed. The executable hash matches the deployment receipt.
- [x] Move Strike Wing, GROPOS and the Modding Editor to the launcher. Keep Play as the main menu game entry. Full arena gameplay is a later phase.
- [x] Use Janek as the reference ground base. Automated checks cover roof coverage, both hangars, access paths, equipment and Alliance decal placement.
- [x] Exercise procedural settlements outside authored mission areas in automation.
- [x] Exercise runway queuing, launch clearance, denied arrival, approved recovery and stowage in automation. The fixture positions the aircraft for touchdown.
- [x] Index all 21 playable systems, 165 celestial bodies, 167 orbital regions and 76 terrain areas. Verify 188 gate pairs and 27,722 ordered routes in WSL.
- [x] Assign consistent freight identities and add local surface and warehouse traffic projections.
- [x] Upgrade the Netherlands service with a verified checkpoint. Confirm world continuity, Rhomin gates, 43 distinct active freight hulls, advancing clock, deliveries and remote launcher status.
- [x] Verify the packaged control-room exit. Fog, precipitation, lens effects and rain audio switched off inside and returned outside.

## Packaged launcher measurements

Offscreen 1920Ã—1080, separate runs with cooling breaks and a 65Â°C stop. These samples cover only the first 2.5 seconds of each route.

| Janek segment | Frames | Mean FPS | p95 ms | Within 16.67 ms | Peak GPU |
| --- | ---: | ---: | ---: | ---: | ---: |
| Control approach | 177 | 71.9 | 14.52 | 100% | 56Â°C |
| Exit | 175 | 71.3 | 15.41 | 97.1% | 54Â°C |

Evidence in Saved/Automation/REA8-play under janek-20261227-115935 and janek-20261227-120050. Each run contains client.log and IsolatedUser/Saved/Logs/JanekWalk.csv.

## Editor client follow-up

Launcher probe in offscreen game mode, 1920×1080, seven seconds per segment. Separate runs with two-minute minimum breaks, 49°C start ceiling and 65°C shutdown. These are camera routes, not character collision tests. The frame target is 95% at or below 16.67 ms.

| Route | Mean FPS | p95 ms | On budget | Peak °C | Capture folder suffix |
| --- | ---: | ---: | ---: | ---: | --- |
| Tower | 71.3 | 15.74 | 97.4% | 57 | 125147 |
| Generator bank | 70.7 | 17.62 | 91.9% | 58 | 125616 |
| Generator repeat | 70.7 | 16.08 | 95.5% | 62 | 131549 |
| Control entry with desk facing aisle | 72.0 | 15.09 | 99.0% | 61 | 131128 |
| Control exit | 71.2 | 15.41 | 98.0% | 58 | 124714 |
| Freight | 71.6 | 15.74 | 97.6% | 58 | 130042 |
| Apron | 70.6 | 16.56 | 95.7% | 58 | 130450 |
| Furnished heavy hangar | 71.5 | 15.19 | 97.0% | 64 | 132013 |
| Furnished light hangar | 71.6 | 16.31 | 96.0% | 62 | 132454 |

Capture paths start with Saved/Automation/REA8-play/janek-20261227-. The first generator run missed the target. Its passing repeat does not establish consistent performance. Client versions 20261227-072800Z and 20261227-080857Z predate the enlarged heavy hangar entrance.

## Janek render checks, editor game build 20261227-192430Z

Isolated launcher, 1920x1080 SM6, 100% resolution, 72 FPS cap. Each walk runs for seven seconds. The last 0.75 seconds of stationary warmup include the 15 to 72 FPS cap change, recorded separately in JanekRamp.csv. Combined percentages include this transition. Earlier tests changed the cap at the start of the walk, so the difference cannot be attributed solely to shadow caching.

| Route | Frames | Mean FPS | Frame p95 ms | Render p95 ms | Within budget | Combined | Peak C | Capture |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Ground crew | 503 | 71.94 | 15.22 | 13.03 | 97.61% | 97.83% | 62 | 002621 |
| Large shelter | 504 | 72.00 | 14.74 | 9.26 | 99.80% | 98.01% | 61 | 003432 |

Captures under Saved/Automation/REA8-play/janek-20261228- with the suffix above. Run 003037 stopped at the 63 C guard before completion and is excluded. Six headless checks passed. Packaged verification remains separate.

## Remaining checks in order

- [ ] Package corrected region parents, full walk probe, lighting, rotated desks and hangar changes. Repeat the route checks on the packaged build, especially the generator bank.
- [ ] Verify the sheltered ground departure sequence with each Alliance fighter, attack craft and LCA. Tow the uncrewed aircraft to the apron, uncouple, board, taxi under pilot control, then use the existing runway launch.
- [ ] Validate both sides of relay loss and replacement, timed supply escort with partial unloading, and airfield capture and repair. Check operations messages, briefing criteria, save and reload, and debrief outcomes in gameplay.
- [ ] Verify rain, heat, cold and illness overlays under the appropriate player conditions.
- [ ] Fly a continuous launch, approach, touchdown and recovery in the packaged client.
- [ ] Compare the same delivery across two clients. Verify visible warehouse and surface handoffs and no duplicate hulls.
- [ ] Inspect a generated settlement outside mission boundaries in play and confirm the Janek template works at another base.
- [ ] Record remaining defects, retest fixes and review closure before advancing to Phase 9.
