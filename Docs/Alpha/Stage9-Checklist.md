# Alpha Phase 9 — Persistent fleets and multiplayer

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
- [x] Acknowledge applied controls and replay only outstanding pilot inputs. WSL94-1231-3 passed 119 Unreal NullRHI checks. A 400 ms replay averaged 2.063 µs inertial, 2.363 µs atmospheric and 2.834 µs arcade across 1,000 trials each. This measures the motion calculation, excluding network transport and rendering.
- [ ] Measure correction tails in a real multiplayer flight with network impairment.
- [ ] Transfer authority to the regional Unreal server for combat and back afterwards. Require versioned acknowledgement, reject stale writes and recover an interrupted handoff.
- [x] In WSL, test late join, competing lease requests, duplicate messages, interrupted transfers and paired gate transit. Verify a single formation in the destination and unique local hulls.
- [x] Terminate a Linux worker mid-lease and recover on a second process. Repeat with two headless Unreal automation workers. Verify real timeout, prior-owner rejection, losses and return to universe authority.
- [ ] Repeat with two packaged dedicated servers running a combat simulation.

## 4. Mining

- [x] Register permanent fields with stable seeds, layout versions and rock indices. Preserve existing layouts when renaming regions.
- [x] Verify depletion, cargo attestation and receipt replay on WSL. Apply the service snapshot to an Unreal asteroid and confirm 12.5% remaining mass yields half collision radius and half mesh scale under NullRHI.
- [x] Connect the dedicated Freeverse beam to a versioned rock-to-hold transaction. Verify partial capacity, fractional tonnes, duplicate requests, restoration and timeline isolation in WSL and a ship manifest under NullRHI.
- [ ] Verify continuous beam input, daily recovery and rendered scale with connected pilots. Station unloading and sales are separate from the rock-to-ship transfer.
- [x] Refill once per UTC day. Simulate seven days of heavy extraction and seven quiet days. Recover up to the original grade profile. Test concurrent claims and missed reset days.

## 5. Missions and sound

- [x] Import the orbital defence platform at unit actor scale into /Game/Models/GOD/SM_GOD.
- [x] Place 24 GOD platforms per homeworld in the orbital region. Eighteen cover the perimeter. The remaining six guard the three Jarnell approaches and the single Marak approach. The count is an SSW design choice.
- [x] Fit each platform with two fusion reactors, sensors, tactical and communications computers, one heavy beam, three pulse cannons, Phalanx and four internal banks of 20 Fusion Torpedoes. No spare missiles are assigned.
- [ ] Confirm beam, bolt and tube placement in a rendered encounter. Verify exhaustion, reloading policy, persistent damage and ammunition after reconnect.
- [ ] Add Jarnell and Marak defence variants with faction markings and correct orbits. Check material paths on Linux and report surviving and disabled platforms in debrief.
- [ ] Add positional gear sounds for Orion and ground hangar shutters. Verify both directions, reversals, repeated requests, end stops and silence when parked.

## 6. Acceptance

- [ ] Compare two independent clients in the same region and different systems through restart. Test campaign saves separately from Freeverse.
- [ ] Measure WSL server cost at 64 players, including network delays and loss. Log simulation time, queue depth, memory, traffic, corrections and client frame times.
- [ ] Run rendered checks sequentially on Classic at native 1920 x 1080, with two-minute cooling breaks, a 51°C start limit and a 65°C cutoff. Target at least 95% of frames within 16.67 ms.
- [ ] Verify backup restoration before scheduling a Netherlands rollout. Recheck persistence after deployment.

See [the full roadmap](AlphaCompletionRoadmap.md) for orbital data and mining rules. GROPOS and Strike Wing follow in Phase 10.
