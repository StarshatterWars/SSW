# Orion walkthrough checklist

17 December 2026 • Phase 7 • editor builds 20261217-172548Z (timing) and 20261217-173831Z (revised doors)

The launcher release 20261217-164629Z includes the upper-deck consoles, computer core and animation assets. The crew assignments and revised sliding leaves are later source changes. Test with the profiling launcher and a copy of the career in its isolated user directory. The editor-only Orion.DeckProbe command requires the OrionDeckProbe flag and an isolated user path.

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
