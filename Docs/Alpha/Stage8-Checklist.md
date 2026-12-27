# Stage 8 — Ground base build-out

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

Offscreen 1920×1080, separate runs with cooling breaks and a 65°C stop. These samples cover only the first 2.5 seconds of each route.

| Janek segment | Frames | Mean FPS | p95 ms | Within 16.67 ms | Peak GPU |
| --- | ---: | ---: | ---: | ---: | ---: |
| Control approach | 177 | 71.9 | 14.52 | 100% | 56°C |
| Exit | 175 | 71.3 | 15.41 | 97.1% | 54°C |

Evidence in Saved/Automation/REA8-play under janek-20261227-115935 and janek-20261227-120050. Each run contains client.log and IsolatedUser/Saved/Logs/JanekWalk.csv.

## Remaining checks in order

- [ ] Include corrected Dawn, Kala and Ilya parent metadata and the full seven-second walk probe in the next client package. The metadata is already on the server. The probe timing has only been checked offline.
- [ ] Repeat control entry and exit. Inspect interior lighting, confirm dry indoor frames and check the dark approach.
- [ ] Walk the tower, generators, freight area, apron and both hangars. Inspect decals, equipment clearance, lighting and shelter transitions. Measure at least 95% of frames within 16.67 ms on each route.
- [ ] Verify rain, heat, cold and illness overlays under the appropriate player conditions.
- [ ] Fly a continuous launch, approach, touchdown and recovery in the packaged client.
- [ ] Compare the same delivery across two clients. Verify visible warehouse and surface handoffs and no duplicate hulls.
- [ ] Inspect a generated settlement outside mission boundaries in play and confirm the Janek template works at another base.
- [ ] Record remaining defects, retest fixes and review closure before advancing to Phase 9.
