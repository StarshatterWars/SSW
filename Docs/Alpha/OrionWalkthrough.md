# Orion walkthrough checklist

17 December 2026 • Phase 7 • editor builds 20261217-172548Z (timing) and 20261217-173831Z (revised doors)

The launcher release 20261217-164629Z includes the upper-deck consoles, computer core and animation assets. The crew assignments and revised sliding leaves are later source changes. Test with the profiling launcher and a copy of the career in its isolated user directory. The development-only Orion.DeckProbe command requires the OrionDeckProbe flag and an isolated user path.

## Checks

- [x] Decks 2–4. Walk through all eight console banks and cross the core in both directions. All 30 PIE checkpoints passed with the expected furnishings and an active animation driver at each stop.
- [x] Verify 11 assigned stations and all five activity types. Check skeletal compatibility, collision, repeat updates and removal on departure.
- [ ] Deck 2 aft watch. Improve the dark area beyond the consoles. Check full seated poses and control reach from a side view.
- [ ] Deck 3 fleet operations. Inspect the second bank from both sides for blank display faces, chair alignment and late streaming.
- [x] Deck 4. Inspect the server aisle and verify the technician and relay crew load.
- [x] Deck 5 duty office. Confirm the denial reason, Shift+X passage, and renewed denial after leaving. Check the fully open wall pockets here and at all six Deck 13 shops from the passageway.
- [ ] Inspect mid-travel from inside the compartment. The final visual run lost focus and Windows restarted after the door crossing. Exclude its frame times.
- [x] Deck 11 aft. Check 4,262 equipment pieces, 282 light positions and 2,788 clearance samples. Inspect both stores aisles and the cross-aisle in Free Mode.
- [ ] Deck 13. Improve contrast on the darker signs and check the corners inside each shop.
- [x] Automated boarding, launch feedback, blast deflector, pilot lift, bridge lift, recovery lighting, approach, debrief retention and guidance tests. All 15 selected tests passed with no test warnings.
- [ ] Fly a continuous sortie from boarding through the aircraft elevator, launch, return, recovery and debrief in a packaged build.
- [ ] Repeat the timed route on the next packaged build. Check other decks separately.

## Deck 11 movement

Launcher-started Unreal Development game, isolated career copy, foreground, sound disabled, 1920 × 1080 at 100% screen percentage, dynamic resolution off. Three 14-second walking windows exclude repositioning and screenshot capture. None of the measured frames lost focus.

| Route | Frames | Average FPS | p95 ms | Worst ms | Within 16.67 ms |
|---|---:|---:|---:|---:|---:|
| Port | 1,077 | 77.00 | 15.22 | 20.85 | 1,065 |
| Cross-aisle | 1,193 | 85.31 | 13.97 | 46.15 | 1,189 |
| Starboard | 1,192 | 85.23 | 14.15 | 35.59 | 1,188 |

3,442 of 3,462 frames met the 60 FPS target (99.42%). Earlier captures during walking caused pauses of up to 1.19 seconds. The editor game also logged startup errors in the experimental EditorToolset and ToolsetRegistry Python scripts.

## Local evidence

- Saved/Logs/PostWalk.log
- Saved/Automation/PocketTest/index.json
- Saved/Review17B/PackagedStartup.log
- Saved/Review17B/IsolatedUser/Saved/Logs/OrionReview*.png
- Saved/Review17C/IsolatedUser/Saved/Logs/OrionReview*.png

## Deck 11 corridor lighting follow-up

Editor build 20261217-181841Z applies Deck 11 corridor direct lighting, local light culling and -0.85 exposure compensation to Deck 2 aft watch and the six Deck 13 shops. The flight apron retains its existing lighting.

- [x] All 15 targeted Unreal tests passed without warnings.
- [x] Checked 260 watch samples, six shop sign positions and 467 room lighting records.
- [x] Checked overhead pipe and grille clearance. Reviewed editor previews one at a time.
- [ ] Inspect the dark far wall in Deck 2 aft watch from player height.
- [ ] Check Deck 13 ceiling highlights and sign readability from the approaches in game.
- [ ] Verify frame times in the foreground after cooling. Complete deck sign-off before deployment.

## Phase 7 command spaces and fighter apron, editor 20261217-201945Z

- [x] Door permissions, bridge lift stops, bulkhead, parking inventory, recovery lighting and watch crew automation passed.
- [x] Checked both Deck 13 ready approaches through the launcher at native 1080p. Both finished grounded at local Z -1942.025 cm. The new ceiling, landing gear and floor plates were visible.
- [ ] Performance remains below target. Starboard 48.81 FPS with p95 26.44 ms, port 44.45 FPS with p95 34.92 ms. Only 18 of 371 measured frames met 16.67 ms. Character materials were still loading in the captures.
- [ ] Inspect edge joins in game. SurveyOrionSeams.py exports installed layout triangles. Run BuildOrionSeams.py with Shapely 2.2 and NumPy, ExportOrionSeams.py in Blender, then FitOrionSeams.py with -FitSeams in Unreal. The strips cover exterior edges within 2 m on D01–11 and D14. The D12 and D13 internal platforms are separate. This is not a watertight hull certification.
- [ ] Check all service spaces, parking clearances, tug alignment and aircraft transfer paths. Reapply OrionReadyBays.py with -FitReadyBays after regenerating the berth inventory.

## Editor 20261217-203801Z

- Full rendered Starshatter suite passed 521/521. SixTabsAndFinalPriceColumns recorded a reserved virtual graphics resource warning (258 GB against a 256 GB budget).
- The two D12 stair turn landings are 30 cm below the deck. Retain the 69145–70155 cm by |9160–9720| cm apertures. The crew round trip failed without both openings and passed after correction.
- To regenerate the lower floor extensions, run SurveyOrionSeams.py in Unreal, BuildOrionLowerDecks.py in Python and ExportOrionSeams.py in Blender twice with -- -D12 and -- -D13. Apply FitOrionSeams.py in Unreal with -FitSeams and the respective deck flag. Source sections reference original hull contours, with the installed geometry subtracted. Decks remain separate collision meshes.
- Use full editor -ExecutePythonScript for CheckOrionLowerDecks.py. A physics control must pass before accepting any trace. Look for both final counts and no Python errors. D12 passed 437/437 and D13 passed 363/363, with 18 opening probes clear. The survey is a triangle centroid test, not continuous walk coverage.
- Transfer tugs use the same carrier signal timer and follow the deployed nose assembly. Verify fork alignment during moving launch and recovery in game. Do not infer that from parking inventory automation.

## Alpha 7 editor 20261217-210409Z

Final rendered suite passed 521/521, with one reserved virtual graphics memory warning. Launcher 85/85, admin 8/8, local economy and prediction 6/6. Launcher walks used an isolated editor client at 1920×1080, 100% screen percentage, six cores and 72 FPS cap. Each lower-deck sample covers two short walks. The bridge sample uses -OrionWindowsOnly with -OrionWalkDeck=2. Two longer D2 runs stopped at the thermal cutoff before completing the window route.

| Walk | Frames at or below 16.67 ms | Mean FPS | Worst leg p95 ms |
| --- | --- | --- | --- |
| D02 forward window promenade | 327/379 | 63.25 | 18.40 |
| D12 equipment passage | 568/573 | 71.8–72.0 | 15.21 |
| D13 ready apron | 570/574 | 72.0 | 15.00 |
| D14 port service aisle | 567/572 | 71.94 | 15.02 |

The original D14 probe at minus 142 m was outside the hull. The inboard skin at the test location lies at minus 145.34 m. The corrected route starts at minus 149.5 m and has an inboard barrier. Deck 2 stays below the 95% target on the window promenade. Retest the packaged client and moving tug coupling before public rollout. The launcher editor runs logged experimental toolset startup failures and Epic social overlay errors. No release package created.

## Phase 7 recorded walk checks, 18 December 2026

Run python Script/CheckOrionWalk.py with one or more OrionDeckProbe log paths. Each measured leg must independently reach 95% of frames within 1000/60 ms. The check requires native 1080p, fixed resolution, focus, sampled floor contact and forward progress between 50 and 250 cm per second. These movement bounds are test tolerances for this walking route. One-second positions cannot exclude a shorter collision glitch.

Rechecking Dec18Deck2P and Dec18Deck2Q gave 407/424 and 406/425 respectively on the 9.3 m promenade. Dec18Deck12C, Dec18Deck13I and Dec18Deck14C each passed both measured legs. This is historical editor evidence. The other bridge walks and packaged client still need separate coverage.

## Phase 7 release checklist, 18 December 2026

The editor checks below are independent of packaged client sign-off. Previous build results remain historical evidence.

- [x] Eliminate the unused Falcon design scale. The runtime attachment test rebinds the ship at both presentation scales.
- [x] Reproduce the Lumen dump scale of 1.0839363964856446e37 on a test mesh. Check the correction, signed scales, zero axes and an oversized instance. The dump identifies the transform but does not give the component name.
- [x] Check moving tow forks on the production deck in automation. Build 20261218-160738Z kept the fork at local X 302 cm through 71.35 m of outbound motion and 8.01 m on recovery. Verify visually again in the package.
- [x] Recheck both aft watch walks and the promenade at native 1080p. Each leg was measured separately in one Deck 2 session. Cooling breaks were between deck sessions.
- [ ] Inspect command seating and fleet operations displays from both sides, room names within door headers, moving door pockets, Deck 13 shop signs and corner lighting.
- [ ] Verify service access, hull edge joins, bay parking and passing clearance in the game.
- [ ] Package after review. Run continuous boarding, elevator transfer, launch, return, recovery and debrief, then repeat timed routes before publishing.

The diagnostic launcher probe accepts orion-walk with SSW_PROBE_DECK and optional zero-based SSW_PROBE_LEG. Deck 2 legs 0 and 1 cover aft watch and leg 2 covers the promenade. Deck 3 stops 0–3 cover both banks and operator views. Legs 4–5 are timed. All fourteen decks support the diagnostic walk. Use Script/CheckOrionWalk.py on each timed log. A single selected leg cannot certify the entire route.

### Deck 13 hitch follow-up, editor 20261218-180917Z

Source checkpoint `111b2409c` passed nine rendered automation tests. Single-leg launcher captures used Deck 13 leg 3, native 1920x1080, full focus, virtual shadows enabled and per-light culling. All four bolt systems compiled on frame zero. The earlier 52.01 ms spike did not recur.

| Start | Within 16.67 ms | p95 | Maximum | Mean normal Sim::ExecFrame |
|---|---:|---:|---:|---:|
| Restored Deck 13 position | 246/262 (93.89%) | 16.86 ms | 21.00 ms | 0.289 ms |
| Fresh isolated profile, clock limits lifted | 287/287 (100%) | 15.45 ms | 16.59 ms | 0.213 ms |

The last run sampled 2220–2325 MHz during movement and peaked at 67 °C on the GPU over the full session. Starting location and clock settings differ, so this is not a controlled clock comparison. The restored position still needs a passing repeat. Keep packaged sign-off open.

## 19 December • Win64 Development 20261218-221521Z

Installed release 20261218-195354Z passed isolated startup. Its executable matched the packaged SHA-256. Timed walks used a separate diagnostic executable and a copy of those installed cooked assets. The installed game was left intact. A final recook and release test are still required.

The diagnostic launcher ran one isolated Free Mode session per deck, with sound disabled, a six-core limit, a 72 FPS cap and at least two minutes between sessions. Resolution was 1920×1080, 100% primary scale, dynamic resolution off and virtual shadow maps on. Fixed native rendering used TAA. Open rooms kept Lumen indirect lighting with reduced sampling and Lumen reflections off. Enclosed passageways used direct lighting.

All 34 timed walks passed the 95% threshold individually. Across 238.63 m, 10,855 of 10,974 measured frames met 1000/60 ms (98.92%). The highest route p95 was 16.56 ms. The longest frame was 33.04 ms. Peak sampled GPU temperature was 65 °C. No measured frames lost focus. Floor and progress were checked once a second. Teleports, settling, screenshots and startup were outside the timing windows.

These are sampled routes, not a continuous tour. Coverage includes the gallery, aft watch, promenade, fleet operations, server and relay aisles, upper corridors, both recreation decks, stores, equipment aisles, six shops and two fighter parking approaches. A travelator approach is not a full belt ride. The four Deck 3 operator cameras showed charts on the screen glass. Some spaces between lights and the upper surfaces of parked aircraft remain dim. Remaining release checks include uninterrupted boarding through debrief, moving door and tow hardware, hull edges and less frequently visited rooms.

Local evidence lives in Saved/OrionQA/E1 through E14. Run Script/CheckOrionWalk.py --verify-vsm on the client.log files. End time identifies each timed segment in the log.

| Deck | End (s) | Distance (m) | Mean FPS | In budget | Share | p95 (ms) | Max (ms) |
|---|---|---|---|---|---|---|---|
| 1 | 15 | 6.17 | 70.87 | 271/281 | 96.44% | 15.41 | 25.58 |
| 1 | 28 | 6.19 | 71.09 | 275/283 | 97.17% | 15.14 | 31.87 |
| 2 | 23 | 18.60 | 72.00 | 861/863 | 99.77% | 14.68 | 22.25 |
| 2 | 44 | 18.60 | 71.99 | 860/863 | 99.65% | 14.59 | 20.53 |
| 2 | 69 | 9.29 | 70.80 | 412/423 | 97.40% | 15.27 | 31.27 |
| 3 | 67 | 6.19 | 67.36 | 256/268 | 95.52% | 16.34 | 31.18 |
| 3 | 80 | 6.20 | 67.75 | 259/270 | 95.93% | 16.56 | 27.18 |
| 4 | 15 | 6.20 | 72.01 | 284/287 | 98.95% | 15.22 | 18.39 |
| 4 | 28 | 6.19 | 71.08 | 277/283 | 97.88% | 15.79 | 33.04 |
| 5 | 15 | 6.20 | 72.00 | 286/287 | 99.65% | 14.82 | 17.21 |
| 5 | 28 | 6.20 | 72.00 | 287/287 | 100.00% | 14.79 | 15.42 |
| 6 | 15 | 6.20 | 71.99 | 285/287 | 99.30% | 14.71 | 17.34 |
| 6 | 28 | 6.20 | 72.01 | 287/287 | 100.00% | 14.68 | 15.45 |
| 7 | 15 | 6.20 | 72.00 | 287/287 | 100.00% | 14.67 | 15.92 |
| 7 | 28 | 6.20 | 71.98 | 287/287 | 100.00% | 14.68 | 15.23 |
| 8 | 15 | 6.21 | 69.85 | 269/279 | 96.42% | 16.11 | 26.71 |
| 8 | 28 | 6.20 | 70.78 | 273/282 | 96.81% | 15.87 | 28.23 |
| 9 | 15 | 6.18 | 70.88 | 272/282 | 96.45% | 15.68 | 31.29 |
| 9 | 28 | 6.20 | 70.97 | 275/283 | 97.17% | 15.55 | 32.55 |
| 10 | 15 | 6.20 | 71.99 | 285/287 | 99.30% | 14.69 | 16.77 |
| 10 | 28 | 6.20 | 72.00 | 286/287 | 99.65% | 14.78 | 17.30 |
| 11 | 15 | 6.20 | 72.00 | 286/287 | 99.65% | 14.93 | 16.77 |
| 11 | 28 | 6.20 | 71.99 | 286/287 | 99.65% | 14.92 | 17.02 |
| 11 | 41 | 6.20 | 72.01 | 287/287 | 100.00% | 14.82 | 15.66 |
| 12 | 15 | 6.20 | 71.99 | 286/287 | 99.65% | 14.69 | 18.55 |
| 12 | 28 | 6.20 | 71.99 | 287/287 | 100.00% | 14.61 | 16.00 |
| 13 | 15 | 6.20 | 71.99 | 285/287 | 99.30% | 14.73 | 17.07 |
| 13 | 28 | 6.21 | 71.93 | 286/287 | 99.65% | 14.60 | 27.32 |
| 13 | 41 | 6.20 | 72.00 | 285/287 | 99.30% | 14.63 | 20.87 |
| 13 | 54 | 6.20 | 72.00 | 286/287 | 99.65% | 14.55 | 16.75 |
| 13 | 67 | 6.20 | 72.01 | 287/287 | 100.00% | 14.65 | 16.15 |
| 13 | 80 | 6.20 | 72.01 | 287/287 | 100.00% | 14.73 | 16.54 |
| 14 | 15 | 6.20 | 72.01 | 287/287 | 100.00% | 14.78 | 16.21 |
| 14 | 28 | 6.20 | 71.99 | 286/287 | 99.65% | 14.76 | 20.27 |
