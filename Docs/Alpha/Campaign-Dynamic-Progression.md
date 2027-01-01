# Campaign mission and news audit

The source is the action list for each campaign in ArtSource/LegacyData/Campaigns, matched by action ID to Content/GameData/Campaigns. These are action IDs within each campaign, independent of flyable mission IDs. Scores below are remaining group value unless the rule compares combatant scores. An available assignment does not by itself prove that the pilot flew or won it.

## 2 · Operation Highland

* Break the Blockade combines actual clearance of Trellis minefields A–E and the loss of the Dantari frigate Udel, registry 805, in Kitts destroyer squadron 6. Requiring Udel is an SSW change. The original action 200 checked five minefield values below 10. Original actions 140–180 could remove mines automatically. Action 555 could destroy Udel at Jalah. These dispatches now observe results.
* Action 200 releases the next situation report, orders and freight escorts 250 and 255. Stallions can receive four escort assignments and Shadow two. These are consequences of opening the route.
* Foothill Ridge 310 is an intelligence check on Dantari battalion 2 above SECRET. Action 330 is the fallback if 310 did not fire.
* Cease Fire 600 requires Dantari carrier group 5 below 500 and destroyer squadrons 5, 6 and 7 below 100, 200 and 300 respectively. Renser Invasion 700 follows by 19,800 seconds, then letter 701 by 21,600 seconds.
* Victory 999 requires Marakan fleet 4 below 4,000. Defeats 997 and 998 depend on Alliance carrier group 6 falling below 3,000 before or after the ceasefire.

## 3 · Operation Shining Fortress

* 200 and 210 offer Defend Titan to Windriders and Chargers in Borova if Alliance carrier group 7 exceeds 3,000. Action 250 now waits for an active defence. A flown defence uses the real hull state. A surviving Titan receives a replacement dispatch and unlocks the withdrawal without playing the destruction film. An unflown defence retains the legacy loss.
* Liberation Day 590 requires the Alliance score to exceed the Hegemony score by more than 1,000. It leads through Silessia 600, Haiche 700, Tantalus 750, Far Horizon 770 and Brotherhood of Iron 830.
* Intel 831 follows 830 and enables patrols 860 and 861 at Vesta for Crosswinds and Javelins, three offers each.
* Victory 999 requires both Marakan fleets 6 and 7 below 7,000 each.

## 4 · Operation Firestorm

* 60, 61, 62, 65, 66 and 68 offer Zolon patrols at Tarsus to Warriors, Broncos, Sabres, Bear, Stormwind and Atlas. The assignments alone do not complete the following fleet checks.
* Kolchev 130 follows 100, which requires 70 and Marakan fleet 3 below 10,000. Intel 200 follows 70 and leads to Masil Gannet 220. Korius 250 requires 200 and Marakan fleet 5 below 9,000.
* Victory 999 requires Marakan fleets 3 and 5 below 6,000 each and Dantari fleet 2 below 4,000.

## 5 · Operation Nightfall

* No explicit mission template actions. Generated sorties can affect the conditions through damage and loss.
* Marakan battalion 4 below 2,000 opens 400, leading to Garrison 405, orders and redeployments. Battalion 12 below 2,000 opens 600 and Trocanther 605.
* Marakan fleet 9 below 4,000 triggers Endgame 680. Below 3,000 it triggers marker 800, the late orders and messages, and the victory paths. Defeats 910–933 use losses or score disadvantage before the corresponding milestones.
* The original opening and Tiger Bay dispatch were simultaneous. SSW separates them by 300 seconds.

## Shared campaign operations

The regional worker submits operationResult on the active sortie debrief. Solo and co-op use the same gates. The launcher reads /campaign-starts once per minute over the existing pinned link. It lists only public flights by campaign and start time. Solo, private and training runs are excluded.

* Shining Fortress holds 3003 for a defence report from either Titan assignment. The worker reports success and titanAlive separately. Patrols after 3013 can secure Vesta.
* Firestorm holds 4005 for one successful Tarsus patrol, then 4009 for Fleet 3 below 10,000. Fleet 5 below 9,000 records Korius.
* Nightfall holds 5009 for Battalion 4 below 2,000. The Endgame requires Battalion 12 below 2,000 and Fleet 9 below 4,000. Fleet 9 below 3,000 records the victory marker. These shared gates use the mission schedule. The local strategic events retain their own authored times.
* Group reports carry faction, groupType, groupId and remaining. These are strategic group values, never player kill counts. The regional worker must supply these results before enabling the gates on a live service.

## Verification boundaries

The offline catalog checks cover action timing, dependencies, report assets and template paths. The WSL timeline test submits simulated regional outcomes. Those checks do not constitute a played campaign, a production combat-worker handoff or verification of narration. The legacy action conditions are evaluated by the game. The shared timeline does not yet run the entire strategic planner independently.
