# Alpha Phase 9 â€” Persistent fleets and multiplayer

The first milestone is two independent pilots seeing the same fleet at the same simulation time, even when they join minutes apart. Test in WSL before proposing any change to the Netherlands service.

## 1. Universe and campaign ownership

- [x] Audit FractalVerse services and checkpoints. [WSL baseline, cold migration and rollback](Phase9-Timeline-Audit.md) passed on disposable data.
- [x] Implement the [native timeline registry and campaign session routes](../../EconomyServer/CampaignSessions.md). WSL verified simultaneous co-op runs, a solo run and Freeverse on one service. Shared membership, immediate revocation, leader-only mission advancement, restart, failed recovery isolation and a real 120-second session timeout passed.
- [x] Local Campaign Operations lobby and browser, invitation acceptance, flight-school admission and eight seats including the leader. Verify UI visually before release.
- [x] Station the Avenger-class light carrier CVL-9 Mentor in the Janek orbital region. Use a dedicated straight-through light carrier derived from Orion systems and exclude the training hull from fleet deployment.
- [x] Station FCL-19 Varkesh at Garden in Isham. Mentor hosts 901 Kestrels and 903 Nightjars. Varkesh hosts 902 Ash Talons and the visiting 904 Ember Drakes. Each squadron has six aircraft.
- [x] Give each trainer three dedicated escorts. Introduce Mentor with Lodestar, Lantern and Fairlead at Janek. Varkesh sails with Tir Saren, Kesh Nar and Ves Kora. Alliance graduates report to Archon CV-2 after T5.
- [x] Catalogue [four light carriers, twelve escorts and eight squadron patches](../../ArtSource/FlightSuits/Insignia/LightCarriers.html). Use the home carrier crest for the pilot helmet.
- [x] Show vessel crests and friendly squadron insignia in Forces details. Restrict hostile formations to KNOWN, LOCATED, TRACKED and ACTIVE. Both tactical browsers list only the pilot's own navy under each ship class, including labelled reserves. Rebuild the register with `ArtSource/FlightSuits/ImportFleetRegister.py` after roster changes.
- [x] Add mandatory T2 Touch and Go Practice after Carrier Qualifications for each faction. The sequence is a normal landing, a wave-off and go-around to landing, then a rolling touch-and-go followed by a full stop and side parking. All five basic lessons are required for graduation.
- [x] Assign CVL-10 Orison (Avenger class) to the Alliance First Fleet and FCL-20 Tir Varen (Varkesh class) to the Hegemony First Fleet. Each operational carrier has one area-defence destroyer, two frigates and two 12-aircraft squadrons. Only the mobile variants carry quantum drives.
- [x] Offer Outer Picket and Ashen Gate through agents outside the story campaign. Verify the player fighter's home ship and embarked squadrons on Orison and Tir Varen.
- [x] Scramble a two-fighter patrol when an operational carrier is threatened and uncovered. Respect preparation time, available aircraft, patrols in preparation and the emergency launch interval. Orison launched two Falcons after 15 seconds of preparation and deck handling.
- [ ] Check both operational carriers under fire with their assigned screens. The isolated firing range removes their escorts, so losses there do not establish battle group survival.
- [x] Keep the original save IDs for T1, T3 to T5 and AT1 to AT3. T2 retains circuit ID 900003. Each basic lesson awards 100 points on first completion. Existing officers retain their commission.
- [ ] Record [Audiate retakes](FlightSchool-Retakes.csv), update the introduction masters and verify timing with the new captions.
- [x] List ten older light carriers and six escorts per yard in the OOB and the tactical reference. Dantari uses the Marakan yard.
- [ ] Fly the three optional emergency yard defences and verify the released ships on campaign restart. Fort Talas Watch offers Borrowed Wings after the withdrawal to Jalah. Borova Fleet Command offers Second Watch after the loss of Titan. Marak Watch offers Last Standard during the Trocanther collapse. Each success releases a carrier and an available escort in that campaign. No timed or fleet-strength trigger applies.
- [ ] Verify mobile light-carrier group deployment, simultaneous escort operations and recovery against a moving deck.
- [ ] Fly both trainers in a rendered build. Check the two briefing-room handoffs, shutter timing, landing gear and external stores at the turnouts. Verify both trainers stay on station during a campaign deployment.
- [x] Verify the offline campaign service locks the authored flight, queues excess pilots, fills vacant seats with AI at launch, records departures as losses and allocates a separate AI reserve flight. See `EconomyServer/tests/campaign_sorties.py`.
- [ ] Connect authenticated multiplayer sortie travel and debriefs to the selected campaign session.
- [ ] Give Freeverse a shared persistent timeline. Save a separate timeline per solo or co-op campaign, with its own clock, progression, fleet orders and casualties. Keep arena sessions isolated.
- [ ] Define campaign membership, who can advance a mission, reconnect and host departure. Test joining another pilot at a different story point without overwriting either career.
- [ ] Scope hull IDs and rewards by timeline. Verify retries, duplicate debriefs and rollbacks cannot duplicate credits, ships or campaign awards.

## 2. Persistent geography

[Offline service checks and remaining integration](../../EconomyServer/PersistentUniverse.md)

- [x] Validate 199 globally unique squadron names and numbers across eight rosters. Keep other formations unique per navy and type. See [identity changes](Formation-Migrations.csv) and [voice review](Formation-Voice-Review.md).

- [x] Verify the service epoch, orbital elements and catalog version at three timestamps. Check 67 primary orbits, 77 secondary orbits and 76 inclined regions against the orbital equations.
- [x] Compare service time on two connected Unreal automation processes with NullRHI. Verify simultaneous Linux clients predict the same timestamped fleet position.
- [ ] Check orbital motion in two packaged pilot sessions over a delayed connection.
- [x] Register settlements, warehouses, bases, stations, outposts and paired Farcasters by permanent ID. Anchor orbital sites by region offsets and ground sites by rotating body coordinates.
- [x] Check Janek Port, a secondary settlement, an orbital base and both ends of a gate after reconnect, restart and a catalog change.
- [x] Save ownership, damage and repairs separately. Exclude temporary mission objects.

## 3. Fleet simulation

- [x] Check destruction, detached hulks, manifest retries and rejection of restored casualties after restart with simulated workers in WSL.
- [x] Exercise the combat lease from Unreal automation against WSL. Verify replay, two losses, one detached wreck and rejection of casualty restoration. Verify salvage, cleanup and replay after restart in WSL.
- [x] Confirm a campaign lease is shared by members and isolated from solo, another co-op campaign and Freeverse. Check worker timeout, recovery and stale writes with a simulated clock.

- [x] Seed the order of battle once. Persist hull membership, formation slots, routes, velocity, orders, damage, ammunition, fuel, cargo and repairs.
- [x] Advance distant fleets on timestamped routes. Verify nearby hulls, system traffic and galaxy summaries. Compare five route samples after checkpoint reload with an independent prediction.
- [x] Measure prediction error, packet-arrival jumps and frame corrections under synthetic delay, jitter, 5% loss, a burst outage and reordered samples at 30, 60 and 120 Hz.
- [x] Acknowledge applied controls and replay only outstanding pilot inputs. WSL94-1231-3 passed 119 Unreal NullRHI checks. A 400 ms replay averaged 2.063 Âµs inertial, 2.363 Âµs atmospheric and 2.834 Âµs arcade across 1,000 trials each. This measures the motion calculation, excluding network transport and rendering.
- [x] Measure correction tails in a real multiplayer flight with network impairment. See the WSL94-1231-5 measurements below.
- [ ] Transfer authority to the regional Unreal server for combat and back afterwards. Require versioned acknowledgement, reject stale writes and recover an interrupted handoff.
- [x] In WSL, test late join, competing lease requests, duplicate messages, interrupted transfers and paired gate transit. Verify a single formation in the destination and unique local hulls.
- [x] Terminate a Linux worker mid-lease and recover on a second process. Repeat with two headless Unreal automation workers. Verify real timeout, prior-owner rejection, losses and return to universe authority.
- [x] Repeat with two packaged dedicated servers running a scripted combat simulation. Direct structural hits exercise persistence. Automated weapon engagements and production worker routing remain separate checks.

- [ ] Add a Customs/Police Zodiac variant with three separate holding cells in the aft cabin and flashing red and blue exterior police lights. Verify access to all three cells and check light visibility from outside the ship.

## 4. Mining

- [x] Register permanent fields with stable seeds, layout versions and rock indices. Preserve existing layouts when renaming regions.
- [x] Verify depletion, cargo attestation and receipt replay on WSL. Apply the service snapshot to an Unreal asteroid and confirm 12.5% remaining mass yields half collision radius and half mesh scale under NullRHI.
- [x] Connect the dedicated Freeverse beam to a versioned rock-to-hold transaction. Verify partial capacity, fractional tonnes, duplicate requests, restoration and timeline isolation in WSL and a ship manifest under NullRHI.
- [ ] Verify continuous beam input, daily recovery and rendered scale with connected pilots. Station unloading and sales are separate from the rock-to-ship transfer.
- [x] Refill once per UTC day. Simulate seven days of heavy extraction and seven quiet days. Recover up to the original grade profile. Test concurrent claims and missed reset days.

## 5. Missions and sound

- [x] Import the orbital defence platform at unit actor scale into /Game/Models/GOD/SM_GOD.
- [x] Place 24 GOD platforms per homeworld in the orbital region. Eighteen cover the perimeter. The remaining six guard the three Jarnell approaches and the single Marak approach. The count is an SSW design choice.
- [x] Fit each platform with two fusion reactors, sensors, tactical and communications computers, one heavy beam, three pulse cannons, Phalanx and four internal banks of 24 Fusion Torpedoes. No spare missiles are assigned.
- [ ] Confirm beam, bolt and tube placement in a rendered encounter. Verify exhaustion, reloading policy, persistent damage and ammunition after reconnect.
- [ ] Add Jarnell and Marak defence variants with faction markings and correct orbits. Check material paths on Linux and report surviving and disabled platforms in debrief.
- [ ] Add positional gear sounds for Orion and ground hangar shutters. Verify both directions, reversals, repeated requests, end stops and silence when parked.

## 6. Acceptance

- [ ] Compare two independent clients in the same region and different systems through restart. Test campaign saves separately from Freeverse.
- [x] Measure WSL server cost at 64 players, including network delays and loss. Log tick cadence, pending inputs, memory, traffic, corrections and headless client frame times.
- [ ] Run rendered checks sequentially on Classic at native 1920 x 1080, with two-minute cooling breaks, a 51Â°C start limit and a 65Â°C cutoff. Target at least 95% of frames within 16.67 ms.
- [ ] Verify backup restoration before scheduling a Netherlands rollout. Recheck persistence after deployment.

See [the full roadmap](AlphaCompletionRoadmap.md) for orbital data and mining rules. GROPOS and Strike Wing follow in Phase 10.

## WSL94-1231-5 offline acceptance

Packaged Development workers and QA launcher clients used NullRHI, existing cooked content and disposable loopback state. The Linux executable SHA-256 started with e93ee0ae6814df9c. The live service was untouched.

1. Two concurrent Linux workers listened on ports 17884 and 17885. Only the primary claimed Orison's formation.
2. The primary accepted version 2 and checkpointed version 3. Replaying the same request left one survivor pair and one hulk. The fixture applies deterministic post-shield hull damage.
3. After SIGKILL, immediate takeover failed. After the actual 120 s lease the standby restored Halberd at 22,000/25,000 with nine Mk7 rounds and 41% fuel, then returned it at 19,000. Orison survived, Shearwater stayed destroyed and Northwake remained a single wreck. Stale return rejected. Universe restart preserved the result.
4. Two pilots in Janus/Janek and Solus/Trellis each saw one hull. Full client, dedicated server and service restart retained their world and hull IDs. First samples were 42.84 m and 45.47 m beyond the last respective client samples. The server continued for about 0.8 s during shutdown. This checks survival of flight progress, not frame-exact equivalence. Separate campaign_sessions checks passed including restart and corrupt-campaign isolation.
5. All 64 pilots flew throughout three measured windows, 32 per region. Each client reported 32 ships at the end. Random delays were 80–160 ms each way with 10,255 of 206,877 datagrams dropped. No input acknowledgement regressed. Peak scheduled relay queue was 1,003 packets.

| Window | Server ticks/s estimated from log frames | Linux worker CPU cores | Peak RSS MiB | Downstream payload Mbit/s | Median pending inputs | Smoothing offset p95 / max m | Sampled client p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Clean 12 s | 29.0 | 0.65 | 499 | 22.95 | 2 | 0.203 / 0.315 | 66.67 |
| Impaired 30 s | 25.0 | 0.91 | 500 | 34.31 | 11 | 0.279 / 4.829 | 66.73 |
| Recovery 12 s | 29.4 | 0.63 | 497 | 23.38 | 2 | 0.233 / 0.650 | 66.68 |

Clients were capped at 15 Hz without visual map streaming. These figures exclude rendered performance. The offset is the local smoothing buffer, not an independent measurement of authoritative position error. Investigate the dip below 30 Hz and pilot 25's peak following an acknowledgement advance from 1430 to 1436.

To repeat, stage the matching binaries under Saved/PairCook, build the launcher with SSWPackageProbe into Saved/FleetLauncher and use new output folders. Run EconomyServer/tests/packaged_fleet.py in WSL with the Linux universe executable and an output folder. For each pilot test, start EconomyServer/tests/pilot_runs.py with those two arguments and a count of 2 or 64. Run Tools/FractalVerse/load_pilots.py on Windows against the same output folder and count. Wait for both processes to finish before starting another run. Test artifacts are under Saved/fvcheck in fleet1231-2, pilots2-1231-1 and pilots64-1231-1.

## WSL94-1231-6 flight response

Use the matching protocol 2 launcher, client and Linux worker together. The controlling pilot's motion and applied input number travel in the lightweight ship update independently of the regional contact list. Positions retain double precision. Regional velocity and orientation use floats. Private cockpit systems and flight plans go to the owner. Short packet gaps retain replay clock alignment. The 400 ms extrapolation limit still applies.

Both 64-pilot NullRHI runs used 80-160 ms delay each way and nominal 5% packet loss. Each pilot ended with 32 visible ships. All received cockpit data. The first 60 and last four clients both had six median pending inputs. Two-pilot restart passed for Janek and Trellis with persistent hull and world identities.

| Impaired window | Baseline | Regional changes | Independent pilot update | Repeat |
| --- | ---: | ---: | ---: | ---: |
| Server ticks/s estimated | 25.03 | 29.88 | 29.51 | 29.72 |
| Median age of newest acknowledged input, ms | 401 | 400 | 334 | 334 |
| Gap between advancing acknowledgements p95, ms | 1,501 | 600 | 266 | 266 |
| Longest gap, ms | 5,009 | 4,067 | 601 | 733 |
| Samples without prediction | 11,761/28,271 | 3,501/28,230 | 14/28,271 | 21/28,225 |
| Active smoothing offset p95, m | 0.470 | 0.478 | 0.412 | 0.413 |
| Maximum smoothing offset, m | 4.829 | 2.640 | 2.261 | 2.625 |
| Downstream payload, Mbit/s | 34.31 | 23.31 | 23.48 | 23.74 |

Run Tools/FractalVerse/flight_metrics.py with Saved/fvcheck/pilots64-1231-1 through -4. The clean telemetry excludes two seconds for discovery publication. Traffic covers each full window. Acknowledgement age uses changed acknowledgements and client log timestamps. The baseline 0.279 m all-sample p95 includes stale intervals without prediction. Active p95 includes predicted samples only. Longest gaps still exceeded 400 ms. Neither test establishes a locked 30 Hz or rendered performance.

## WSL94-1231-7 dedicated flight timing

Development build motion98, Linux worker 5cc25b69648c and matching Win64 NullRHI clients. The dedicated worker schedules against elapsed time and recovers small overruns gradually. Owner motion retains the fractional remainder at 20 updates/s. Regional contacts rotate through three cohorts at 30 Hz. Client reconciliation advances the prior pose with the flight integrator before replay.

Two offline runs used 32 pilots each in Janek and Trellis. All 64 had cockpit data and saw 32 ships each. Direct server interval timing rounded to 30.00 Hz in clean flight, impaired flight and recovery on both runs. The slowest clean tick was 54.67 ms. These tests cover manoeuvring without weapons.

| Impaired flight, 80–160 ms each way | Capture 6 | Capture 7 |
| --- | ---: | ---: |
| Observed loss | 4.97% | 4.97% |
| Tick intervals | 905 | 904 |
| Within 1 ms of 33.33 ms | 99.0% | 99.6% |
| Tick p99 / max, ms | 33.446 / 44.303 | 33.435 / 35.927 |
| Advancing acknowledgement gap p95 / max, ms | 201 / 600 | 201 / 668 |
| Samples without prediction | 7/28239 | 11/28228 |
| Active smoothing offset p95 / max, m | 0.409 / 2.641 | 0.406 / 1.986 |
| Total downstream payload, Mbit/s | 25.23 | 25.16 |

Reproduce with Tools/FractalVerse/flight_metrics.py on Saved/fvcheck/pilots64-1231-6 and -7. The pace field uses direct tick samples. serverHz remains a log-derived estimate for older captures. Optional SSW_SCHED_TRACE=1 samples Linux main-thread counters every 5 ms. The 44 ms outlier included approximately 44 ms of main-thread CPU time. Across both impaired windows, 88 of 125 offsets over one metre on advancing acknowledgements followed gaps over 250 ms. The offsets measure residual presentation smoothing after blending. They do not measure raw position error. Longer combat sessions and real network links remain unverified.

## WSL94-1231-12 flight input bursts and high latency

Motion99 Linux FractalVerse bcc2a0a28cb0 and Win64 2ef7eae6b2b1 passed the offline loopback runs after a reboot. Earlier attempts stopped at 42 or 48 during startup and were excluded. The packaged ControlOwnershipAndTimeout regression passed. The worker keeps the newest unapplied sample in the current control slot and sends changed acknowledgements on the next controller tick. The 250 ms input timeout and 400 ms prediction limit remain in force.

Both captures ran 64 launcher clients at 15 Hz with NullRHI, 32 flying in each of Janek and Trellis. Each run used 12 seconds clean, 30 seconds impaired and 12 seconds recovery. Run Tools/FractalVerse/flight_metrics.py on Saved/fvcheck/pilots64-1231-11 and -12. Use --stress on load_pilots.py for the second profile. The relay varies latency independently per direction.

| Impaired window | 11 baseline | 12 stress |
| --- | ---: | ---: |
| Injected one-way delay, ms | 80–160 | 210–290 |
| Observed packet loss | 4.97% | 10.03% |
| Direct server tick rate, Hz | 30.00 | 30.00 |
| Intervals within 1 ms of target | 904/904 | 894/904 |
| Tick p99 / max, ms | 33.476 / 33.501 | 33.522 / 36.239 |
| Newest acknowledged input age median, ms | 333 | 600 |
| Advancing acknowledgement gap p95 / max, ms | 201 / 533 | 266 / 800 |
| Samples without prediction | 1/28211 | 10/28206 |
| Active smoothing offset p95 / max, m | 0.415 / 2.329 | 0.608 / 3.268 |
| Aggregate downstream payload, Mbit/s | 25.05 | 26.00 |

All pilots retained hull ownership, saw 32 local ships and received cockpit data. No acknowledgement regressions. Recovery had no missing predictions. The stress recovery offset p95 returned to 0.167 m. Baseline prediction gaps were less frequent than in captures 6 and 7, although the p95 residual increased slightly. Offsets measure remaining smoothing after blending. This covers flight without combat. It does not measure rendered responsiveness or the Netherlands host.

### 64-pilot combat capture 4, 2026-12-31

Offline WSL Linux worker 5a83b801eecc and 64 headless Win64 clients 313e3b27a33e. Local evidence in Saved/fvcheck/combat64-1231-4/analysis.json. Enable --combat on both pilot runners and validate with flight_metrics.py.

32 Falcons per region at Janek and Trellis attacked stationary Orion-class defenders from 4.5 km. The sustained run protected the pilots and replaced destroyed carriers to keep 64 active for 54.7 seconds. The earlier unprotected run lost full flight concurrency after 5.91 seconds. All clients received guided tracks. The server observed 1,450 attacking bolts, 256 missiles, 1,742 defensive rounds and hull damage in both regions. Only two interceptions were recorded. Defensive effectiveness needs investigation.

| Window | Mean Hz | p99 ms | Worst ms | Missing predictions |
|---|---:|---:|---:|---:|
| Clean after warmup | 30.00 | 33.55 | 37.02 | 40/8928 |
| 4.98% packet loss | 30.00 | 33.44 | 35.13 | 63/28215 |
| Recovery | 30.00 | 35.40 | 37.83 | 142/10847 |

A 57.20 ms interval coincided with range startup outside the steady windows. During loss the estimated main-thread CPU p95 was 24.57 ms. This test does not establish single-region dogfight capacity or rendered client performance.

### Single-region point defence, 2026-12-31

WSL development worker 668e02961777, headless Win64 pilots 313e3b27a33e. All 64 Falcons attacked one stationary Orion at a time in Janek, with protected pilots and replacement defenders as in capture 4. Orion alone has six Vanguards and four Phalanx cannons. The earlier Orion group exercise seeded tracks, skipped seeker delay and included Mk7 escorts.

Use pilot_runs.py with 64 --combat --single for the flat 4.5 km edge case. Add --patrol for the separate 15 km attack at elevations +/-9 and +/-27 degrees. Run load_pilots.py with the corresponding directory and 64, then flight_metrics.py against that directory. No live server needed.

- Capture 5 before the fix had one intercept and 117/122 logged impacts without tracks. Capture 6 showed that early seeker assignment alone failed. Vectors exclude carriers from their target mask. Powered capital sensors now check hostile missiles on closing collision paths independently of seeker lock.
- Capture 7 after the fix still failed the flat interception check. 67/132 impacts had no track, 63 were deck or arc blocked and two tracked without release. Zero kills. The launch radius is inside the 5 km Vanguard minimum and both missiles' 10 km minimum. Keep this stress case separate.
- Capture 8 passed 15 km combat verification. 256 launches, 52 kills (25 Phalanx, 27 Vanguard), 90 logged impacts. All 16 untracked impacts followed samples showing depleted hull. Other unaccounted launches are not confirmed kills. Different geometry prevents a direct kill-rate comparison with capture 5.
- Mean server rate was 30.00 Hz in each capture 8 window. Clean/loss/recovery p99 intervals were 55.03/33.85/43.59 ms with 25/0/8 intervals above 40 ms. Loss measured 4.97%. Prediction gaps remain (1624/8932, 3894/28210, 2533/10851). Consistent pacing remains open.

### Orion close defence, 2026-12-31

- Idle AI frigates, destroyers and cruisers screen their group's carrier when orders allow. Use complementary bearings and place dorsal batteries below the carrier and ventral batteries above. Prioritize inbound carrier threats and account for missile acceleration and drag in short-range lead.
- Offline WSL combat64-1231-14, Linux 59aca05aeddc, Win64 313e3b27a33e. Use pilot_runs.py with 64 --combat --single --fleet and check flight_metrics.py. All 64 headless launcher pilots fired in Janek. Flat 4.5 km saturation starts inside normal missile minima. The fixture holds the guards at assigned stations and keeps attackers active. Moving formation acquisition and turns still need verification.
- 256 launches, 33 confirmed Phalanx kills (Asher 11, Wardstone 9, Shaw 6, Courageous 2, Orion 5). Capture 12 recorded six before the lead change. Capture 13 timed out during startup and is excluded. 106 impacts on carrier hulls and 19 on escorts. Do not count unresolved shots as kills. Asher and four successive Orions were lost. The range replaces only the carrier to sustain load.
- All 64 active for 55.33 seconds, mean 28.84 Hz, p99 74.92 ms, longest tick 608.64 ms. During 4.97% loss the mean was 29.57 Hz. Combat telemetry passed. Sustained 30 Hz and carrier survival under saturation remain open.

### 31 December 2026 - strategic service and regional combat

- [x] Netherlands universe service upgraded with a verified shutdown checkpoint and rollback binary. Revision 510466 restored with 676800 deliveries. The private WSL adapter returned the same world ID and 376 Farcasters. The WSL tactical process listens on loopback only.
- [x] Packaged Linux server and four headless Windows pilots, duel4-1231-2. All four fired and took damage in 2v2. 18 bolts, four missiles, 22 damage events. 301 measured ticks, 30.00 Hz, p99 33.531 ms. No injected loss.
- [ ] Moving fleet saturation remains open. combat64-1231-16 measured 29.56 Hz and p99 55.615 ms. 65 of 256 intercepted, 83 carrier impacts, nine escort impacts and three carrier losses with range replacement. Scripted group movement reached 539 m with 56.9 m maximum station error. Repeat after owner damage update staggering. Four-pilot results do not establish 64-pilot performance.
- [x] Automate local start, restart and idle retirement by region. See [regional pool](../../Tools/FractalVerse/RegionPool.md). Linux Development 1b6684be9344, WSL NullRHI. Janek retired while Jarnell stayed active. Duplicate demand used one worker. After a hard kill the replacement waited for the 120-second lease, returned Orison and Halberd at version 6, then saved and exited. Service restart preserved Northwake's wreck, Shearwater's loss and Halberd's damage, fuel and ammunition.
- [x] Wire the managed WSL Join Flight path to the regional pool. Linux 6791f092047d, match-1H98ju. Two reservations shared Orison's worker, 100 agents and 745 OOB definitions came from the universe service. Checkpoint 4 survived worker loss, recovery rejected the stale owner and return 8 survived a service restart.
- [ ] Verify signed-in client flights with actual weapons fire and loss recovery through managed admission. Public matchmaking and rollout remain separate.
- [ ] Bound temporary freight inventory growth. Validate compaction on an isolated checkpoint, including stranded cargo, reservations, replay and balance conservation before live cleanup.

## Agent mission authority

- [ ] Move independent offer generation from UAgentCatalogSubsystem to the universe service. Resolve eligibility from the authenticated pilot, agent, training, ship, location and cooldowns. Return expiring offer IDs with display information.
- [ ] Reserve one active mission per pilot across campaign and Freeverse admissions. Bind campaign seats to verified pilot identities first. Keep campaign membership separate from occupying a seat.
- [ ] Persist acceptance, mission seed, objectives, deadline, progress and settlement. Only accept events from the owning worker. Recover the existing assignment after a transfer. Preserve campaign loss rules on disconnect.
- [ ] Make completion and rewards idempotent. Test simultaneous accepts, reconnect, worker crash, timeout, abandonment and repeated debrief requests. Include active independent missions in private Ops once the server owns them.

## 1 January 2027 - Phase 9 verification

- [x] RegionWX-0101. Two clients and the Linux worker matched 14 regional weather samples in offline WSL. Calendar tests cover orbital boundaries.
- [x] Moving Orion screen, 64 pilots. At 4.97% loss the worker averaged 30.00 Hz. 74 interceptions and 66 carrier impacts across four carrier spawns. This is a load check, not a carrier survival pass.
- [x] Two mining requests competed for one rock. A stale write was rejected. Both holds and depletion survived restart.
- [x] Twelve carrier checks and two GOD grid and armament checks passed without rendering.
- [ ] Verify carrier and GOD visuals, shield effects, missile departures and damage in a rendered session.

### Campaign 6 — End Game opening arcs (private development, no public schedule)

- [x] GOD-0101. Verify four sealed 24-round banks on a spawned platform and the generic 20-round Fusion default.
- [x] Two 25-second offline runs against twelve scripted Falcons with autonomous target selection, the original forward scan cone and a 30 Hz simulation clock. Both logged 38 pulse releases, 32 impacts, two concurrent locks and zero torpedo launches. Pulse traverse is +/-75 degrees. The 0.2 s refire delay is unchanged.
- [x] Validate both Endgame agent chains, the 94-scenario import, faction isolation and heading conversion.
- [x] Verify 250 km scan setting, independent mount assignments, and rate-limited pitch and yaw toward an elevated broadside track without translation.
- [x] Run 32 seconds against each 24-platform grid and two attacking carriers. Marak logged 14 releases and 10 impacts, Jarnell 6 and 4. Each had two simultaneous weapon locks on one platform.
- [x] Replay a failed step in both new chains. Grid97 exercised retry, rejection of duplicate results and a journal reload in a second Unreal process.
- [x] Grid97 headless opening checks. Each run covered 32 seconds with 24 GOD platforms. Platform releases and hits were 9/7, 11/10 and 16/9 at Marak and 3/2, 6/2 and 6/4 at Jarnell, in reconnaissance, escort and finale order. Full playthroughs remain open.
- [ ] Alliance playthrough with Orion and Antares. Ghost Bearings, Iron Tide, then Endgame at Marak.
- [ ] Marakan playthrough with Dragon and Serpent. Silent Crown, Crimson Wake, then Endgame at Jarnell.
- [ ] Check persistence after relaunch and ensure neither arc advances a numbered story campaign.
