# Phase 8 gameplay research | 27 December 2026

SSW baseline 2ba7d3990 on alpha-phase-7. Static inspection only. Paths below starting with a module directory are relative to Source/StarshatterWars. Findings describe this revision. Tests below are proposals.

## 1. Make contact quality an explicit mission choice

The most useful finding is in SSW itself. Three different decisions consume the same observation.

* Sim/SimContact.cpp 179–182 requires a sample, zero error and age at most 1,000 ms for HasFix. Tests/OperationsTests.cpp 67–85 constructs a two-second-old report, reconnects and expects the report to exist without a firing fix. The next observation updates the same track.
* Ship/Ship.cpp 2424–2482 chooses the local or shared picture, then matches object identity. Mission/MissionEvent.cpp 231 onward uses that lookup for TRIGGER_DETECT. The trigger itself checks neither age nor positional error.
* Ship/Weapon.cpp 761–789 checks HasFix on the AI guided-secondary path and counts matching friendly inbound damage. FighterTacticalAI.cpp 273 onward also checks the fix for carrier-anchored patrols. These checks have distinct scopes.

**Why it matters.** A scenario author can want an early warning on a bearing alone, or require a precise current observation before advancing a strike. Treating those as one event risks premature objectives. This is a static mismatch in predicates. No end-to-end false trigger was reproduced.

**First test.** Extend the reconnect fixture through MissionEvent. Run local silence, delayed sharing, fresh scan, continued tracking and expiry. Preserve legacy detection. Add an opt-in confirmed-fix trigger, with exactly one activation per intended transition. At 1,000 ms a zero-error sample qualifies, at 1,001 it does not. A passive bearing must still allow warning. Test reacquisition after expiry separately.

## 2. Command | mission authoring and AI

Fresh inspection of the installed Command - Modern Operations directory. Command.exe x64 PE SHA-256 474ed6d38c2d981d2e50890d182d757058ae43bda16d534696b8d0caf78cace6. REA managed metadata parent ev_77b0faed3f0d5f85ef68553ef97bbaa4d0ca5ba134263442087d70be18bbab47 reported partial coverage. The evidence below comes from readable XML and Lua. No inference about hidden engine algorithms.

Run from the project root with Python 3.

    python Tools/Research/cmo_scenario_inventory.py "C:/Program Files (x86)/Steam/steamapps/common/Command - Modern Operations"

| Observed structure | Northern Inferno | Red Tide |
|---|---:|---:|
| Scenario entries / scenario files / XML override files | 15 / 15 / 15 | 12 / 12 / 12 |
| Pass score range, raw | 33–4333 | 170–3000 |
| Unit entries / unique unit keys | 200 / 178 | 510 / 487 |
| Mount / magazine nodes | 69 / 149 | 410 / 135 |
| SensorActive / SetFuel nodes | 58 / 25 | 367 / 75 |
| CargoAdd / CustomOODA nodes | 0 / 0 | 383 / 1 |

These are element counts, not simultaneous forces or proof of persistent campaign inventory. Repeated keys alone cannot establish continuity.

**Planning.** Treat Janek as a reusable base with mission-specific overrides for stores, active sensors, readiness and cargo. Validate stable IDs against the base before loading. A test should run two missions in both orders and compare their initial inventories and the unmodified base. Explicitly declare which losses persist. Keep score thresholds local to the mission. Check that restraint and protecting transports can pass Open Passage without maximizing kills.

**Reaction.** Red Tide, 9. Deja Vu.ini contains one CustomOODA entry with Detection, Targeting and Evasion. This is a single example. Units and defaults are unverified. In AIAgent/FighterTacticalAI.cpp 61–63, 220 and 670, one difficulty-dependent delay serves both secondary selection and threat reaction. StarshipTacticalAI.cpp 60–68 and 171 has its own delays. Split only where needed. Track initial observation, target commitment and maneuver start separately on simulation time. Do not restart the same decision on every sensor refresh. Compare continuous reports with interrupted tracking and a change of target. Preserve existing behavior for unspecified profiles.

**Release policy.** All 20 QuickBattle Script.lua files mention weather, mission assignment and emissions control. Seven mention loadout lookup and both reading and writing weapon-release settings. These are lexical counts. A2A BVR Duel, 1965 lines 257–305 derives a range from weapon data and a selected factor, distinguishes target categories and inherits other fields. An SSW extension could apply a mission range preference after ROE and track validation, before salvo commitment. Retain point-defense urgency and the pilot exceptions. Record the first rejection reason and effective policy source. Test identical tracks with inherited settings, a shorter range, an expired fix, a saturated target and hold fire. Reassignment must recheck eligibility.

## 3. EVE | first fix the meaning of acknowledged

Fresh static xdis metadata from C:/CCP/EVE Online/tq/code.ccp via Tools/ReverseEngineering/read_legacy_bytecode.py. No client execution. Digests below are SHA-256 prefixes of decompressed members under eve/client/script.

| Member | Prefix | Original bytecode line evidence |
|---|---|---|
| parklife/fleetSvc.pyj | 8f441b82dd50cb | 946–963 per-item state. 1097 timing check. Global, bubble and system send paths at 1117, 1131 and 1144 reference membership, timing and scope. |
| ui/shared/fleet/fleetbroadcast.pyj | 9f3f8e62db0063 | 150–165 history and click actions. 293–301 local updates and filter changes. |
| ui/shared/fleet/fleetBroadcastCont.pyj | d18acd8c2eb0f6 | 202–290 latest banner, scope selection and local notifications. |

Client references establish interfaces only. Server enforcement and exact cooldown are unknown.

**Concrete SSW issue.** Display/FleetOperationsDlg.cpp 103–119 compares the escort target, but ATTACK falls through to an action-only comparison. Lines 354–369 label an order acknowledged based on that comparison. A changed revision is required for completion tracking separately. If an old attack on A remains active after a failed order against B, the predicate can still return true. The caller also supplies EscortTarget to the comparison, so changing only the switch is insufficient. This is a source-level counterexample, with actual delivery failure still to reproduce.

**Regression test.** With A already targeted, drop the transmission for B. Require no new acknowledgement and no completion attributed to B. Restore communications, deliver B, verify target identity and a correlated receipt. A repeat should read already active unless a new acknowledgement arrived. Check formation requests separately since formation changes may preserve the active order.

**Then extend** the existing Rally, Request cover and Attack priority target buttons at 285–287. Distinguish a request for assistance from a command that replaces orders. Give requests a sender, stable target ID, scope, timestamp and expiry. Test two groups in one system, a third across a gate and a disconnected recipient. Collapse duplicate requests while preserving different targets. Never let an informational broadcast grant a sensor fix.

## 4. Earth & Beyond | define the outcome before cleanup

Fresh release/client.exe PE inventory under EA GAMES/Earth & Beyond, SHA-256 82663b2f99f639f4e49d43083b0e2bc0d7ed8b76a95eeb22dd9cc9d6079f7562. The Ghidra 12.2 search hit its startup timeout. An independent read-only ASCII scan found file offsets 0x78275c, 0x782784, 0x782968 and 0x79aaa0 which distinguish expiry, completion, forfeiture and eligibility labels. Labels support UI distinctions only. The local docs/Master_Design.docx, one-based document-order w:p paragraphs 18913–18923, 19324, 19461 and 19678, describes forfeiture, cleanup, survivor-based defense and failure when a scan target is destroyed. This is design evidence.

AIAgent/DynamicMissionAI.cpp 249–260 resolves timeout before local combat evaluation. Lines 320–325 treat a missing ward like a destroyed one and absent raiders do not contribute to Alive. Escort also requires arrival at 376–386. Payment uses a receipt at 582–586. The restoration risk depends on when actors become available.

**Test** a save during an escort, restoring the journal one update before the ward and raiders. No win or loss while restoration is pending. Record destruction explicitly. Add a separate timed-defense variant with survivor counts only after confirming the baseline. Test the timer boundary, duplicate resolution after reconnect and cleanup of spawned actors. Keep current kill objectives unchanged.

## 5. Nexus | scripted consequences for losing one facing

The Steam copy was absent from the registered library. Rechecked saved Ghidra output, not a fresh executable. Saved/NexusAudit/review.log 271–288 ties named references for shield loss, disabled equipment and entering an area to distinct candidate functions. Saved/NexusAudit/00671d70.txt 322–332 shows a numeric shield hold setting next to an engine hold setting. No timing units or runtime use proven.

Mission/MissionEvent.h 93–98 has damage, destroyed, detection and compound triggers. MissionEvent.cpp 219–229 calculates hull damage. A ship can lose one shield facing with intact hull. Add a facing transition event for mission authors. Test a sector at zero while reserve fluctuates. Emit once, require sustained recovery before rearming, and retain all legacy hull thresholds. Use it to cue an escort intervention in training.

## 6. Star Citizen and KSP | separate simulation from presentation

Star Citizen LIVE was present. Prior PTU coverage stays scoped to that version. KSP was absent from the registered Steam library. See [grid evidence](OrionGridAndPlanetStudy.md) and [PTU and KSP metadata](PlanetAndContractReview.md) for versions and evidence IDs.

* **Janek.** PTU candidate ranges 2d37c98 and 2d8644c reference terrain material controls. They cannot establish placement algorithms. Across current Source and Plugins C++ files the NeighborBiome and NeighborWeight fields appear only in HyperPlanetClimate.h and .cpp. Lines 299–319 blend tint but select weather family from the primary biome. Audit the actual PCG graph separately. Test a transect across a boundary in both directions at a frozen epoch. Compare tint, prop counts, precipitation transitions and base exclusion with the same seed. Smooth prop density independently of weather. Keep indoor suppression absolute.
* **Orion.** Earlier PTU evidence includes grid and lift asset labels. Existing OrionDeckMotion and OrionMoverComponent already account for supporting surfaces. Test one lift while the carrier turns. Verify local feet stay planted and world velocity is inherited once on exit. Avoid a second carrier transform.
* **Distant traffic.** KSP 1.12.5 managed references at RVAs 11A18C and 246ED0 distinguish physics packing from vessel loading. SSW Actors/ShipActor.cpp 3699 onward suppresses distant maneuvering effects. This is a rendering choice. Benchmark an independent simulation policy with an unloaded visual, a coasting contact, an incoming seeker and a rendezvous. Compare position and velocity with a full-rate reference at wake-up. Measure p95 frame time and worst wake-up separately. A camera turn must never decide an authoritative hit.

## Tool review and next steps

Installed skills include both Ghidra interfaces, ILSpy, REA native and managed inspection, evidence reporting, C++ debugging and Unreal performance. The plugin directory returned no direct Ghidra or ILSpy result. The curated OpenAI skills list had no additional dedicated game-binary analyzer. Jupyter Notebook could help compare test data. No installations made.

Prioritize the incorrect-target acknowledgement fixture, then delayed contact semantics, then save restoration. Each has a small falsifiable test before any gameplay rebalance. No game execution, gameplay changes, deployment or performance results in this review.
