# Flight, terrain and contract findings for SSW

20 December 2026. Read-only inspection of installed Steam clients, Earth & Beyond documents and Star Citizen PTU. No game in this comparison was launched. File offsets and RVAs are hexadecimal. Only the SSW walkthroughs can establish the effect on SSW frame time.

## 1. Star Citizen and Genesis

[CitizenCon Direct 2025 at 1:15:12](https://www.youtube.com/watch?v=_n9bXJnkgBQ&t=4512s) describes using shared ground and orbital colour inputs. Around 1:16:06 the speakers discuss terrain tiles carrying erosion and bedrock data. [At 1:21:48](https://www.youtube.com/watch?v=_n9bXJnkgBQ&t=4908s) they explain how terrain shading can represent vegetation beyond mesh range. See the [transcript](https://sc-archive.subliminal.gg/video/_n9bXJnkgBQ) and [original Genesis presentation](https://www.youtube.com/watch?v=wYvPpQ25XGc). Older [CIG material notes](https://robertsspaceindustries.com/en/comm-link/transmission/17991-Alpha-312-Postmortem) already described biome-dependent deposits on upper surfaces. That feature predates the Genesis demonstration.

Local PTU change 13416434. The [earlier inventory](OrionGridAndPlanetStudy.md) and the new REA PE result agree on SHA-256. A separate read-only scan matched x64 RIP-relative address loads to strings, then located enclosing PE exception table ranges. These are candidate code references, possibly fragments. They do not prove which features shipped enabled or reproduce any shader math.

| PTU file offsets | Candidate range starts (RVA) | Direct evidence |
|---|---|---|
| 90b24a8–90b2560 | 2d37c98 and 2d8644c | Both ranges reference the same eight controls covering ground breakup, cliff albedo noise, separate soil and geological colour variance, two scales of soil overlay, and middle and far lookup distances. |
| 90b4eb0, 90b5040 and 90b5400 | 2c44f4a, 2c47100 and 2cff8c0 | Distinct labels for ground-level ecosystem, large-scale ecosystem and slope calculation. Order and grid sizes unknown. |
| 90a9328 and 90a9360 | 12cbb0 and 12c6d0 | Separate resource and biome mask query labels. This does not establish a mining formula. |
| 90b3d98–90b3ff0 | 2d0c720 | Controls for deletion work per frame, backlog threshold in ticks, regular and on-demand cell retention and a probability blend switch. The range is consistent with settings registration. No defaults or active scheduling inferred. |
| 90b0b98–90b0e48 | String inventory only | Wind map, gusts, altitude falloff and humidity-dependent night cooling. |

**Application to SSW.** [HyperPlanetClimate.cpp](../../Source/StarshatterWars/Hyper/HyperPlanetClimate.cpp) blends two climate profiles into a tint. [NativeTerrainActor.cpp](../../Source/StarshatterWars/Actors/NativeTerrainActor.cpp) writes that tint to the terrain material. Neither observation establishes a match to the orbital texture. Test one Janek shoreline across orbit, descent, approach and ground using a fixed sun and matching surface coordinates. Compare exposed rock, sediment and tree cover independently. Use stable body coordinates and the same coarse coverage for distant shading and nearby scatter. Wet ground and seasonal snow may change appearance without reseeding settlements or foliage. Keep exclusion masks ahead of both the visual and collision passes.

[WorldScape grid code](../../Plugins/WorldScape/Source/WorldScapeCore/Private/WorldScapeRoot_Grid.cpp) limits pending work by spawn count. The threaded path defaults on and dequeues work. The array front removal at line 341 is in the other path. Check the actual runtime setting and profile both creation and retirement before changing either. Measure collision readiness at the runway, delayed removals and stale jobs on reversal. Verify that two approaching pilots cannot create duplicate solid props.

## 2. Kerbal Space Program

Steam version 1.12.5, build 03190. REA managed metadata summary for Assembly-CSharp.dll, independently checked with a .NET PEReader scan of method bodies. Only selected type and field references were followed. The complete REA response exceeded its transport limit. The local scan read metadata tokens without loading game code. [Physics.cfg](<C:/Program Files (x86)/Steam/steamapps/common/Kerbal Space Program/Physics.cfg#L334>) defines distinct values for loading a vessel and changing its physics state.

| Situation | Load | Unload | Unpack | Pack |
|---|---:|---:|---:|---:|
| Prelaunch, landed, splashed, orbit, escaping | 2250 | 2500 | 200 | 350 |
| Flying | 2250 | 22500 | 2000 | 25000 |
| Suborbital | 2250 | 15000 | 200 | 10000 |

These are raw config values. In flight, the configured pack distance exceeds the unload distance. The table alone cannot determine the order of transitions. For background on coast versus powered flight see the [patched-conics discussion](https://space.stackexchange.com/questions/28223/are-patched-conics-and-by-induction-ksp-useless-for-simulating-ion-propulsi/28224).

| Managed method RVAs | References observed |
|---|---|
| 11A18C | OrbitPhysicsManager.LateUpdate references GetSituationRanges, pack, unpack, GoOnRails and GoOffRails. This ties the configuration to a physics transition path. |
| 246ED0, 244CD8, 244E20 | Vessel.Update uses situation-specific load and unload values. GoOnRails references Pack. GoOffRails references Unpack and frame velocity changes. |
| 118A04, 118FA8, 119378 | OrbitDriver tracks state vectors, evaluates them at universal time and handles sphere-of-influence transitions. |
| 25866C, 258138 | VesselPrecalculate references next orbital position, velocity and post-integration velocity correction. |
| 21DDB8, 21E380 | PQS.UpdateVisual uses target velocity, speed-dependent maximum level and separate subdivision and collapse thresholds. UpdateQuads references maximum frame time. |
| 23C20C | FloatingOrigin.setOffset references frame velocity and terrain shader offset. |

**Application to SSW.** Separate asset residency from simulation detail. A distant coasting craft needs a reference body, epoch and state vectors. Keep a powered approach, combat, tow, landing gear contact or imminent collision under active simulation even outside the camera. At handoff, sample both frames at the same time, preserve relative velocity including rotation and compare the predicted and actual first local pose. Use different entry and exit boundaries and warm the destination before the crossing. Test a reversing approach and a moving carrier at the same time. Choose distances from SSW speeds and measured load times. KSP's configuration is a comparison point only.

## 3. Nexus

The [gate study](NexusGateReview.md) found a freighter whose ability to escape depends on intact equipment. In the Steam installation, universe/tactics/commands/Player_Guard.command lines 27–51, 71–110, 124–196 and 209–225 set up aggressive, defensive, stealth and no-fire states. Defensive guard evaluates threats with respect to the protected ship. The stealth branch has a detection event. Group_Guard.command lines 139–159 reference formation, following the protected ship and choosing a secondary target. Player_JumpOut.command lines 65–68 and 258 include formation startup and cancellation. These are script paths, with no measurement of scheduler frequency.

**Application to SSW.** The current [dynamic contracts](../../Source/StarshatterWars/AIAgent/DynamicMissionAI.cpp) send hostiles after the pilot even on escort duty. A stronger escort would threaten the freighter and let the pilot intercept, screen or disable attackers. Keep the convoy's destination while defensive targets change. Cover retreat, broken jump equipment and restoration of control on cancellation. Preserve authored paired gates.

## 4. Earth & Beyond

The local [Master Design](<C:/Program Files (x86)/EA GAMES/Earth & Beyond/docs/Master_Design.docx>) is design evidence. Paragraph numbers below are zero-based document-order w:p indexes, including table cells. The file includes unfinished sections. It cannot establish live server rules.

| Paragraphs | Findings |
|---|---|
| 9255–9266 and 9287–9289 | Standing affects access to advanced contracts, docking and services. Actions can affect related factions. |
| 16159–16165 | The design links local exchange values to a reference value. Temporary or cyclical events influence supply and demand. |
| 18909–18923 | Personalized terminal offers, three personal contracts and an additional group job. Leader-controlled cancellation and shared rewards. |
| 19194–19203 | Courier creation filters possible ports by jump distance and chooses a sponsor and cargo. |
| 19243–19253 | An escort can dock and resume with the pilot. Timeout consequences differ according to destination sector and the escorted ship's survival. |
| 19385–19388 and 19458–19461 | Interception targets travel between locations. A third party can remove a target without earning the pilot a reward. Defense payouts scale with survivors. |
| 19543–19545 and 19735–19746 | Patrols require visits within a deadline. Bounties name a target class, quantity, sponsor and reward. |
| 18915 versus 19786 | The general rule pays at a terminal, while one bounty example credits immediately. Treat settlement timing as an explicit SSW decision. |
| 19788 and 19846 | Retrieval and pickup descriptions are incomplete. The document supplies no authoritative salvage procedure here. |

**Application to SSW.** A completed objective, a delivered item and a settled reward are different facts. Preserve them across saves and guard the payment with a contract receipt. The 7a recorder and warrant designs require return to the launch dock or the airborne departure fix. The five-second salvage hold is an SSW choice.

## Evidence identifiers

- Star Citizen PTU — REA PE inventory ev_ecb3fc4e43676adff7f3dc21562103408ef6125b6364737a1872735ff07d08dc. SHA-256 7698554922fab31f4f2d3d213831e72e0acb0389c57f2ab88c2f9b491953ef8b.
- KSP — REA managed summary ev_e5e3ebe9a55fc4644c3a64be55e03a2580fb5e508b3383757db1f7bf7b2cb9f1. SHA-256 d9e42483f25ee80a9c11d6c1c0a0d29b4ec78c1e08d76c971b71580c9cce51e4.
- Nexus DX9 — REA PE inventory ev_cad480dfd776695fc4a2afa0d8d1e3cad9bdcdc1ed4cfec0716386f7a0d70414. SHA-256 02dff4b7a9f32c03734dcfad4432e67a5ba06f7f55ff7f015abef4dd10566497.
- Earth & Beyond — REA PE inventory ev_e7924c4c6bbbc687172fe0705cd4d81a5d6b02adeb4aef4ea23bdf7ad939f8fe. Design DOCX SHA-256 143AD577C537B91CD5899ABF9666081961D9C5658E668FF534B92CD34E4C5B47. PE inventory identifies the client. The design findings above come from the document.
