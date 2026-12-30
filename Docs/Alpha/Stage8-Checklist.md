# Stage 8 - Ground base build-out

**Closed 30 December 2026.** The following dated checklists preserve the scope and limitations of each run. Earlier unchecked items are historical. Current work is tracked in [Phase 9](Stage9-Checklist.md).

- Build 20261230-170355Z passed 591 Unreal checks, six native economy checks and packaged startup. All seven Classic apron samples passed the 95% at 60 FPS target at 1920x1080. Those samples do not measure whole missions.
- Last Mile, restart-20261230-222821. Three isolated launcher clients connected to the Netherlands world. A 200/1,000 kg checkpoint paid nothing. Completing delivery paid 5,000 credits and 20 points. Reload preserved 55,000 credits, the debrief and the save hash. This used an isolated agent and pilot, without writing a live account.
- Agent history, janek-20261230-230856. Verified the debrief in the standard 1140 by 850 layout, scaled to 1014 by 756 at 1080p. The visual check used a copy of the completed assignment.
- Janek, janek-20261230-225813. Scripted capture by both sides, enemy repair refusal, restoration and radio status passed. A separately authored campaign follow-up was outside this check.
- Deferred work includes voice recording and further investigation of the old virtual-shadow timeout. Prior circuit checks and geometry checks do not amount to a fresh flight of every shutter variant. Store preparation is separate from the phase.

Release reviewed 28 December 2026. Scope follows Launcher/roadmap.json. A checked automation item records the specified test only.

**Feature freeze, 30 December 2026.** Limit Stage 8 work to defect fixes and verification of existing features. Voice recording remains deferred.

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

## Packaged Janek verification 20261227-194218Z

Windows Development package from 77154a96f, isolated QA launcher. Offscreen 1080p SM6, virtual shadows enabled, 72 FPS cap. Each moving camera route ran for seven seconds with at least two minutes between runs. Combined includes the stationary cap transition. Capture folders use Saved/Automation/REA8-play/janek-20261228- followed by the suffix.

| Route | Frames | Frame p95 ms | Render p95 ms | Within budget | Combined | Peak C | Capture |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| GroundCrew | 504 | 15.32 | 11.22 | 98.61% | 98.38% | 59 | 010454 |
| LargeShelter | 504 | 14.60 | 8.66 | 99.40% | 99.46% | 59 | 010656 |
| GroundCrew | 504 | 14.22 | 8.46 | 99.60% | 98.18% | 60 | 010928 |
| Tower | 504 | 14.81 | 11.07 | 99.01% | 96.70% | 57 | 011215 |
| Control | 504 | 14.77 | 10.64 | 99.80% | 99.64% | 61 | 011444 |
| Exit | 504 | 14.56 | 8.74 | 99.21% | 98.00% | 58 | 011722 |
| Freight | 504 | 14.68 | 8.59 | 99.21% | 97.83% | 58 | 012000 |
| Apron | 502 | 14.81 | 9.08 | 98.41% | 96.15% | 58 | 012238 |
| HeavyHangar | 504 | 14.44 | 7.86 | 99.40% | 98.00% | 61 | 012516 |
| LightHangar | 504 | 14.68 | 8.77 | 99.21% | 98.19% | 59 | 012754 |
| ReadyRoom | 503 | 15.06 | 10.95 | 98.81% | 97.29% | 60 | 013032 |
| RepairBay | 504 | 14.77 | 9.76 | 99.80% | 98.19% | 60 | 013310 |
| Generators | 504 | 14.60 | 7.68 | 99.60% | 97.45% | 59 | 013550 |

Initial packaged walks passed on default buffers. One additional ground crew launch (010126) failed before measurement with DXGI_ERROR_DEVICE_HUNG. The NVIDIA dump identified a read page fault with CullPerPageDrawCommandsCs active. The table uses ordinary GPU Scene buffers via isolated Engine.ini, matching the new Windows setting. Direct NVML sensor polling replaced repeated nvidia-smi calls. No fault recurred in these runs. Causality remains unconfirmed. Confirm the setting in the next clean package without the profile override. These camera checks do not verify surface collision or the player departure sequence.

## Ground operations checks through 20261228-051625Z

- Win64 Editor passed all six Janek tests. Aircraft survey uses runtime hull scales. Prospector and Crew Shuttle now share the Zodiac scale. All eight Eagle rails were checked against the gear sweep with four store meshes, including size consistency on release and restoration for reuse.
- Across successive launcher Editor runs at Janek, Falcon, Eagle, Zodiac, Stormhawk, Thunderbolt, medical, Prospector, cargo, SWACS and crew variants reached launch and verified parking after a staged return. The harness advances to the runway exit after takeoff. This leaves continuous touchdown, manual controls and packaged performance open.
- Shared runway geometry checked for six design rows. Apron automation checked markings for Janek Station, Foothill, Tanis, Lovo, Tiger, Radix and civilian Telmera Starport. Verify each on its own terrain with live assignments and check runway grading and clearance. IFF does not identify a navy.

## Airfield circuits on 28 December 2026

- [x] Fly continuous Falcon circuits with the packaged 20261228-063415Z client at Janek (123802) and Foothill (141345). The release passed 585 automated tests. The packaged Tanis flight exposed terrain regeneration and clearance problems.
- [x] Repeat launch, autoland and confirmed parking through the isolated launcher using Editor game builds at all seven sites. Evidence lives under Saved/Automation/REA8-play/janek-20261228- followed by the local run ID.

| Site | Run | Peak RTX temperature |
| --- | --- | --- |
| Tanis | 174523 | 52°C |
| Lovo | 175604 | 51°C |
| Tiger | 182911 | 51°C |
| Radix | 184229 | 54°C |
| Telmera | 191538 | 51°C |
| Foothill | 192501 | 52°C |
| Janek | 193716 | 51°C |

The Tiger retry followed a terrain clearance fix. Telmera hit a GPU timeout (185309) and a separate thermal stop (190531). Its successful retry, Foothill and Janek used reduced rendering settings. These are functional checks only. Investigate the timeout and measure performance on the next package. ATIS reported a storm over Janek with cloud base at 500–501 m AGL.

## WorldScape second pass

- [x] Editor build 20261228-203224 passed 13/13 automation checks (203425). The Tanis launcher circuit (203510) recorded one base mesh build, zero regeneration requests, accepted autoland and verified Falcon parking. Peak GPU was 52°C. The earlier cache-only run (201838) recorded two mesh builds because BeginPlay cleared the construction mesh.
- [x] Reviewed Foothill and Janek departure and pickup stills. They show a tug, runway exit and return to the hangar. A still cannot verify continuous camera clearance.

- [x] Janek 211757 completed in rain with virtual shadows on, one terrain build and verified parking at 52°C. Defer the transient system map radius for the initial frame. The launcher enforces 100% screen percentage and the runs used a 15 FPS cap.
- [x] Win64 Editor 20261230-022632 launcher 023144. Telmera Starport passed all 13 phases, including auto-landing and delayed recovery after parking. Peak 56 C. The isolated override did not take effect. The log showed virtual shadows enabled. One successful 15 FPS circuit does not establish the cause of the earlier timeouts.
- [x] Radix Base, Shadow Canyon 022835. After grading the terrain around Canyon Exchange and activating ground collision, all 24 secondary town tile instances passed floor, open-road and frontage queries. Peak 55 C. Four camera captures. No first-person walkthrough.
- [ ] Deferred Telmera GPU investigation. Runs 205611 and 211310 timed out during virtual shadow rendering at 50–51°C. Removing terrain casting alone failed and was reverted. The Classic run below completed with virtual shadows off. It also changed other settings.

## 29 December 2026 launcher follow-up

- Falcon passed all 13 phases at Janek, Tanis, Lovo, Tiger, Radix and Foothill on 20261228-203444Z. Janek Eagle, Thunderbolt and Stormhawk also passed. Standard Zodiac accepted autoland but timed out before rollout. Capped at 15 FPS with accelerated ground movement. Telmera remains deferred.
- Local two-client service check matched 53 response pairs over 33 revisions and 247 journey identities. Separate launcher replays 074945 and 075210 found one Zodiac cargo hull per stop on both legs from Hermes to Dante. Rendering still reported a distance-field precision ensure on region switch. Two read-only Netherlands projections agreed on all 132 journeys. No server restart needed.
- Development build 20261229-091400, launcher 091602. Grading high and low terrain brought Janek Port from 260.9 m to 29.2 m. Four generated satellite-town groups, road and buildings confirmed by camera. Overhead fog, pedestrian collision and a second base still need review. Headless 091939 passed 7/7.

## Airfield follow-up

- The extended launcher diagnostic completed the original Janek circuit on Zodiac (092605, peak 49 C) and Zodiac Medical Ambulance (094107, peak 48 C). Both reached the stand before recovery release. The ambulance check initially compared its row ID against the displayed design name. These runs used the long approach, not the revised circuit.
- Voice-overs are deferred until Audiate is available again. Keep them outside the Phase 8 closure criteria.

## Local circuit and relay checks, build 20261229-103711

- [x] Headless 103913 passed 11/11, peak 45 C. Airfield bake checks sample approach envelopes at the seven sites. They do not replace rendered checks of the actual runway circuits.
- [x] The generic relay repair job generated outside Solus for all three security pools. Broken Circuit supplied its original written briefing without requiring audio.
- [x] Launcher development circuits at Janek, with the revised local route and automatic recovery. Zodiac 104126 reached rollout in 273 seconds, peak 49 C. Falcon 105249 reached rollout in 246 seconds, peak 48 C. Both released recovery after parking. Mean absolute difference between the average of reported endpoint speeds and distance per sample interval on final was 0.53 m/s for Zodiac and 0.74 m/s for Falcon. These capped runs do not establish 60 FPS.

## Remaining checks in order

- [x] Package corrected region parents, full walk probe, lighting, rotated desks and hangar changes. Repeat the route checks on the packaged build, especially the generator bank.
- [x] Janek launcher development circuits, Win64 Editor 20261229-134057, 23/23 automation checks. Standard Zodiac 134342, Falcon 135415, Zodiac Medical Ambulance 140401, Fleet Cargo Shuttle 141534, SWACS 142329, Prospector 143310 and Crew Shuttle 144238 passed all 13 phases. Nose gear attachment recorded twice per run, recovery after parking. Guided finals ended at 50.00 m/s with peak longitudinal jerk below 0.09 m/s^3. GPU peak 49 C. Functional 15 FPS runs only. Camera clearance and packaged FPS remain separate checks.
- [ ] Verify the sheltered ground departure sequence with each Alliance fighter, attack craft and LCA. Tow the uncrewed aircraft to the apron, uncouple, board, taxi automatically to the original hold and wait for Launch.
- [x] Win64 Editor 20261230-012741, isolated launcher circuits at 15 FPS. Falcon 013151 (52 C) and Zodiac 014203 (55 C) both completed 13 phases. The 8 m and 24 m shutters opened before tow, closed after taxi and reopened before pickup. Six crossing captures per circuit showed clear frames. The first Zodiac return crop is tight. Both releases followed parking. Remaining variants still need the new shutters checked.
- [x] Development automation 20261230-012741 passed 24/24, peak 50 C. Mid-transfer reload with both hulls removed restored the berth past the deadline, retained partial crate time and paid escorted cargo once. A recreated relay retained the completed reset. Capture and repair used both sides and a serialized campaign state. These are in-memory reloads.
- [x] Solus 2206 launcher rerun flight-20261230-015200, peak 51 C. Reset and verification preceded the return. Debrief recorded 3/3, 125 points and 2,500 credits. The harness was stopped at debrief.
- [x] Verify the Janek Falcon recovery shot through the hangar doorway. See the seven packaged circuits below. Large-bay evidence is recorded separately.
- [x] Win64 Editor 20261228-221519, headless 19/19 (janek-20261228-221719, peak 46 C). Solus / Broken Circuit provisions a Falcon and one friendly Relay1 after the blockade. Solus / Last Mile independently tests timed cargo transfer, save/restore, loss, diversion and proportional payment. Cargo is mission-local.
- [x] Broken Circuit, Solus 2206. Launcher development build 20261229-112519, flight-20261229-112726. Relay_0014 showed the briefing caption. Remote reset and signal verified, return and visible debrief passed 3/3 for 125 points. Exit 0, peak 47 C.
- [x] Last Mile launcher combat flight-20261230-040058, Win64 Editor. Single Falcon, three raiders, 84/90 gun hits, 4/4 missile hits. Escorted 1000/1000 kg, 5000 credits, 20 points and confirmed relief jump. Partial transfer covered by automation only. Debrief screen not visually checked.
- [x] Win64 Editor 20261228-224837, headless 19/19 (janek-20261228-225037, peak 47 C). Janek Station changed sides both ways through scripted events. Campaign save/reload preserved the owner and partial repairs. The tests checked the restrictions for pre-serviced aircraft, fuel and ammunition.
  - Target the named base with an IFF event to transfer control. A Damage event with message `Airfield` takes two parameters. Combine runway (1), power (2), fuel (4) and magazine (8) in the first parameter. Use 0 in the second to disable, or the owning IFF to repair. For example, [15,0] disables all services and [3,1] restores the runway and power for side 1. Other damage events retain their normal hull effects.
  - [ ] Validate a playable capture scenario with queued and serviced aircraft, operations messages, follow-on mission and debrief.
- [ ] Connect the tested JanekOperations rules to live mission events and persistence. Validate both sides of relay loss and replacement, timed supply escort with partial unloading, and airfield capture and repair. Check operations messages, briefing criteria, save and reload, and debrief outcomes in gameplay.
- [x] Win64 Editor 20261228-230149, headless 20/20 (janek-20261228-230350, peak 47 C). Verified condition calculations, rain and shelter gating, swimming, snow, illness and the four overlay texture loads.
- [x] Packaged 20261228-203444Z via launcher 1.0.45, janek-20261229-015510. Checked six controlled 1920x1080 viewport captures after the loading fade. Rain droplets cleared under simulated shelter. Heat produced sweat, cold produced frost and illness produced green speckling. Peak 61 C, exit 0.
- [x] Janek large hangar shelter boundary. Launcher development walk 20261229-022927 used a possessed third-person test character under controlled heavy rain at 1.6 m/s. Exposure went from 1 to 0 on entry before the camera crossed, then back to 1 on exit. Three 1080p captures confirmed the overlay transition. Peak 56 C. This checks weather, without validating MetaHuman foot placement or other buildings.
- [x] Repeat the seven circuits on the next package with the terrain fixes, weather and beacons. Record frame times. The performance target remains open.
  - 20261228-203444Z packaged Janek Falcon circuit 20261229-023255 passed through the launcher. ATIS reported storm and rain, autoland accepted, stand (-20.75, -75) reached before recovery release. Exit 0, peak 51 C. Functional run capped at 15 FPS. Doorway camera and performance remain ungraded.
- [x] Compare the same delivery across two clients. Verify visible warehouse and surface handoffs and no duplicate hulls.
- [x] Hermes region switch, Win64 Editor launcher replay janek-20261230-031304. Cull inactive ship visuals when observing a different region from the pilot. All four stops matched one cargo hull each, no precision ensure or logged errors, peak 50 C. Packaged confirmation pending.
- [x] Inspect a generated settlement outside mission boundaries in play and confirm the Janek template works at another base. Janek and Radix were surveyed offscreen.
- [x] Record remaining defects, retest fixes and review closure before advancing to Phase 9.

### 30 December 2026 verification

- [x] Win64 Editor build 20261230-043035, run janek-20261230-043040, 6/6 passed, peak 48 C. Isolated save slots preserved partial transfer progress, completed delivery and relay reports, credits and points without a second payout. Verified second Falcon assigned to guard the courier. Freeverse now advances personal escort and relay objectives with remote traffic enabled. These tests covered disk reload in one process. Packaged supply escort verification follows below.
- [x] Last Mile packaged restart, 20261229-235517Z, Saved/Automation/REA8-play/restart-20261230-053740. The verification launcher started three distinct headless clients against the same Netherlands world with an authenticated catalog. Isolated checkpoint at 200 kg, resumed and delivered 1000 kg, then reloaded identical debrief and save hash with 55000 credits and 20 points. Peaks 49/48/46 C. JSON results passed with non-null visual spawn warnings. Unreal lacked the HTML template. This checks local mission persistence while connected, not remote account synchronization or visual agent history.
- [x] Janek Zodiac Ambulance launcher circuit janek-20261230-040831 on build 20261230-035857, peak 64 C. All three shutter crossings clear in each direction, recovery reached parked.
- [x] Janek automated clearance run janek-20261230-043346 on the new editor build, peak 48 C. All ten aircraft passed the geometry check. This does not count as ten rendered flights.

### Frozen package checks, 30 December 2026

Isolated Win64 Development builds, separate from the signed 20261229-235517Z release. Local evidence is under `Saved/Automation/REA8-play/frozen8`. Run IDs below use local time on 20261230. Start at or below 51 C with at least two minutes between runs. Stop at 65 C.

- [x] Packaged Hermes replay 134417 on 20261230-083948Z. One hull at each of four stops, stable identity within each leg, no distance-field precision ensure. Fixed case-sensitive lookup at Dante in the cooked build and checked moon-specific texture paths first.
- [x] Packaged Falcon circuits on 20261230-083948Z. Cooked the missing fence mesh directory. Each site logged 13 ordered phases, ATIS, four blocked pedestrian boundaries, three clear door samples each way, landing clearance and parking before release. Inspected recovery stills including tug and shutter crossings. The first native Janek run 135008 hit the 65 C stop during taxi. The seven completed runs used a 15 FPS cap and 60% render scale. See `circuit-*/frame-summary.json` and `IsolatedUser/Saved/Logs/Circuit.csv`.
- [x] Native 1080p apron performance passed on 20261230-144828Z. See the Classic lighting results below. On 20261230-095247Z the isolated apron walk now selects the requested base independently of the aircraft circuit. Each seven-second walk used offscreen D3D12 SM6, 100% scale and a 72 FPS measurement cap. None met 95% within 16.67 ms. These short walks measure the apron only. Render and GPU timings overlap.

| Airfield | Circuit / peak C | Apron / peak C | FPS | Frame p95 ms | Within budget | Game / render / GPU p95 ms |
|---|---|---|---:|---:|---:|---|
| Janek | 135328 / 61 | 145713 / 59 | 53.31 | 28.03 | 40.21% | 4.94 / 28.13 / 22.55 |
| Tanis | 140021 / 57 | 150013 / 62 | 57.98 | 26.92 | 49.14% | 11.92 / 25.04 / 21.98 |
| Lovo | 140717 / 61 | 150259 / 59 | 46.66 | 41.92 | 35.17% | 35.04 / 32.07 / 31.71 |
| Tiger | 141419 / 58 | 150544 / 59 | 49.84 | 29.50 | 29.23% | 9.84 / 29.31 / 23.45 |
| Radix | 142110 / 59 | 150830 / 60 | 57.13 | 29.47 | 50.88% | 14.95 / 25.71 / 22.51 |
| Foothill | 142805 / 62 | 151115 / 60 | 48.56 | 31.61 | 25.88% | 19.95 / 30.94 / 26.01 |
| Telmera | 143506 / 57 | 151400 / 60 | 53.61 | 27.85 | 34.93% | 5.11 / 28.04 / 22.64 |

Telmera completed with virtual shadows enabled. The earlier timeout did not recur in these runs. Check render and GPU work at all sites and investigate game-thread stalls at Lovo and Foothill before closing the performance item.

- [x] Hermes repeat 152238 on 20261230-095247Z passed 4/4, peak 50 C.
- [x] Settlement fix 20261230-102756Z. Keep the remote camera in charge of terrain streaming during isolated surveys. Fill the gaps between the 800 m block groups within occupied kilometre cells. The shoulder is visual only. Radix 153105 and Janek 153408 passed 24 and 32 floor, road and wall checks respectively. Radix wide shot shows ground between blocks. Janek weather obscures part of the wide view. Tanis and Lovo had no satellite lots in the selected scenes, so the aborted surveys there provide no collision evidence.
- [x] Corrected the camera action and single-mission fallback paths. On 20261230-103927Z the missing camera and mission table warnings cleared in Radix 154403 and Janek 154705, with all 56 settlement samples passing again. These checks verify asset resolution, not individual key presses.
- [x] Janek thunder and shelter. ThunderSFX is a SoundClass. MS_SSW_Thunder plays the Thunder wave. The 20261230-153808Z cook and 20261230-160012Z Development package produced working playback. Launcher walk 211529 on Classic recorded rain 1 → 0 → 1, strike and rumble stopped inside and resumed outside, and the large shutter opened and closed. GPU peak 53°C. Verified component state and screenshots only, without a listening test.
- [x] Verified Last Mile history in the standard Agents panel and dispatched capture and repair events with radio feedback on Janek. See closure evidence above.

### Airfield rendering retest, 20261230-112919Z

The shared Orion open-compartment settings now follow the surface climate lifetime, including native heightfields. All seven logs confirm the lower Lumen probe density, fallback reflections, native TAA and coarser volumetric fog grid during the walk, followed by restoration of the previous values. Virtual shadows remained enabled. The native ground view now takes precedence over the orbital backdrop during local camera handoffs. The duplicate surface in Lovo's sky disappeared. Remote surveys still use the planetary scene.

Same isolated launcher procedure and timing window as above. Each row records one seven-second sample. Weather and system load can vary. These are apron measurements, not full-flight FPS.

| Airfield | Run / peak C | FPS before | FPS after | Frame p95 ms | Within budget | Game / render / GPU p95 ms |
|---|---|---:|---:|---:|---:|---|
| Janek | 164946 / 54 | 53.31 | 56.80 | 26.66 | 41.46% | 8.31 / 26.19 / 21.43 |
| Tanis | 163846 / 58 | 57.98 | 68.17 | 20.57 | 78.41% | 3.35 / 20.40 / 17.14 |
| Lovo | 163310 / 58 | 46.66 | 69.00 | 20.97 | 78.05% | 3.46 / 21.16 / 17.79 |
| Tiger | 164131 / 58 | 49.84 | 57.53 | 26.49 | 44.17% | 7.17 / 26.33 / 22.77 |
| Radix | 164416 / 57 | 57.13 | 64.80 | 23.66 | 68.06% | 8.84 / 23.26 / 17.43 |
| Foothill | 163601 / 57 | 48.56 | 62.04 | 23.66 | 53.69% | 3.84 / 23.68 / 19.30 |
| Telmera | 164701 / 56 | 53.61 | 61.59 | 23.66 | 56.15% | 3.91 / 23.56 / 19.57 |

All sites improved their measured averages. None reached the 95% frame-time threshold. Profile Janek and Tiger first. Both still exceed the budget on the render thread and GPU while game-thread p95 is below 9 ms.

Regression checks on 20261230-112919Z passed in sequence. Lovo 165245 completed the Falcon circuit with all six doorway checks and parking confirmed, peak 49 C at the camera cap. Radix 165935 passed all 24 satellite settlement samples and the visual ground check, peak 49 C. Hermes 170232 passed all four cargo handoffs, peak 50 C.

### Classic lighting, 20261230-144828Z

The seven packaged apron walks passed on the RTX 4090 Laptop GPU. The launcher ran one offscreen 1920 x 1080 D3D12 SM6 test at a time, with 100% render scale, a 72 FPS cap, at least two minutes between runs, a 51 C start limit and a 65 C cutoff. Each sample covers about seven seconds of movement. These results do not measure full circuits, ship interiors or integrated GPUs.

| Site | Run, 30 Dec | Frames | FPS | p95 ms | Within 16.67 ms | Peak C |
|---|---|---:|---:|---:|---:|---:|
| Janek Station | 200007 | 504 | 71.98 | 15.149 | 100.00% | 54 |
| Tiger Base | 200254 | 503 | 71.78 | 14.995 | 99.40% | 57 |
| Tanis Base | 200544 | 503 | 71.97 | 14.866 | 99.40% | 55 |
| Lovo Base | 200822 | 504 | 72.00 | 14.824 | 100.00% | 56 |
| Radix Base | 201107 | 503 | 71.98 | 14.938 | 100.00% | 55 |
| Foothill Base | 202450 | 503 | 71.94 | 15.060 | 97.42% | 55 |
| Telmera Starport | 201634 | 504 | 72.00 | 14.781 | 99.60% | 55 |

Foothill initially scored 94.62% and 93.78%. A lower shadow budget scored 97.02%, but the original Classic settings passed on retry, so the extra reduction was omitted. Background video was reported during earlier tests. The runs do not isolate its effect. Telmera completed without a GPU timeout. The cause of the earlier virtual shadow timeouts remains unconfirmed.

## Immediately after Phase 8

- [ ] Prepare the Epic Games Store Coming Soon page in the Developer Portal. Check the existing submission and review feedback first. Verify the Early Access FAQ, Fractal Dev Games attribution, USD 19.99 base offer, artwork and wishlist preview before requesting review or publication.

## Phase 9 audio

- [ ] Add spatial gear sounds to Orion and surface hangar shutters on opening and closing. Start the gear sound when the shutter actually moves and play a mechanical stop when it reaches either end. Check full cycles, reversals and repeated requests so audio never stacks or continues while stationary.
