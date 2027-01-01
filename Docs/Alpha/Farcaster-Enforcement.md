# Farcaster police and customs

## EVE read-only comparison

Local Tranquility client 24.02 build 3857798. No launch, account interaction, live attachment or server access. REA MCP inspected the offline SQLite schema. Resource paths were resolved from resfileindex.txt and English string records read as text without executing or deserializing the pickle.

- REA ev_e837c1320f4efe0ce6ccf1384e4bd5a6b14576980d161b3eb3e3af21a20411e6 identified npcStations in bin64/staticdata/mapObjects.db. A separate read-only count for [corporation 1000125](https://eveinfo.com/corporations/1000125/concord) yielded 91 rows across 59 systems and six operation IDs. Station counts do not predict dispatch strength or response times.
- agenttypes.fsdbinary contains CONCORDAgent. English records 140984, 141029 and 141034 identify an undercover contact, Tevis Jak. This supports a [story contact](https://wiki.eveuniversity.org/The_Blood-Stained_Stars/Chapter_1_-_Quality_of_Mercy). It does not establish a repeatable generic CONCORD job pool.
- Records 709911-709913, 709918-709919, 709921 and 709990 describe Traffic Stop. Records 713610-713629 cover spectator, repatriation, postal and market traffic, with distinct closure, smuggler escape and civilian casualty outcomes. [CCP patch notes](https://www.eveonline.com/news/view/patch-notes-version-22-01) confirm the Homefront activity and a failed-site payout fix. No server thresholds or spawn formula were recovered.
- Records 59843, 63883, 73983 and the contrabandtypes resource distinguish customs and fines. [CCP criminal response](https://support.eveonline.com/hc/en-us/articles/203208902-CONCORD) applies after unlawful aggression. A [suspect flag](https://support.eveonline.com/hc/en-us/articles/203268571-Suspect-Timer) alone is a different state. SSW should keep crime response separate from the authority granted by an NPC contract.
- Separate repeatable activities include [Incursions](https://wiki.eveuniversity.org/Incursion) paying CONCORD loyalty points and [Rogue Analysis Beacons](https://support.eveonline.com/hc/en-us/articles/4408566646162-CONCORD-Rogue-Analysis-Beacon-CRAB) attracting drones with local interference limiting reuse. See records 250909, 586788 and 1025633. Neither is a customs inspection.

## SSW dispatch

Each existing Police and Customs station has two local agents. Their empire matches the OOB station. Graduated pilots of rank 1 or above need a serviceable hull. The six independent contracts reuse existing objective handlers and reward scales. No campaign progression or changes to player hostility.

| Desk | Contract | Existing worker objective |
| --- | --- | --- |
| Police | Four Corners | Four-point CAP, defeat raiders and return |
| Police | Distress on the Approach | Intercept a hostile flight |
| Police | The Gate Collector | Personal kill on a marked outlaw and return |
| Customs | False Manifest | Triangulate a transmitter, approach and return |
| Customs | Chain of Custody | Keep a transport alive to rendezvous and eliminate raiders |
| Customs | Silent Witness | Retrieve a recorder in a shuttle with 0.05 t capacity and return |

The isolated universe test in EconomyServer/tests/enforcement_jobs.py submits synthetic worker receipts. It checks locality, faction, training, hull selection, cooldowns and reward replay across all twelve stations. Flight, target selection and docking require separate in-game verification.

## Traffic Stop

The seventh job belongs to FarcasterCustoms. A commissioned graduate needs a serviceable ZodiacPolice. The variant uses the Zodiac hull and existing sensor suite. It is available to all empires subject to the issuing station's usual faction check. No other Zodiac qualifies.

1. Select an inbound NPC with powered sensors. Stay within 1,500 m for three continuous seconds. Changing targets, switching off the scanner or exceeding range resets the hold.
2. The assignment seed picks one of three NPC manifests for restricted cipher relays. Avionics and carbon composite are legitimate. The alert only follows a successful scan.
3. Pursue the runner and stay locked within 500 m for four seconds. At 90 seconds the runner escapes. Weapons remain on hold. Hull damage or loss of any of the three transports fails the job, regardless of source.
4. Recover at the departure dock or original airborne position for the local job. The server requires a recovered completion report. The base award is 4,800 credits, plus 900 for a timely return and 180 for recovery. Enforcement starts at zero, ranges from -100 to +100 and changes by +2 for a completed stop, -1 for escape and -5 for harm.

The portable policy in EconomyServer/include/TrafficStop.h runs in the local Unreal Freeverse simulation and on the universe mission desk. The desk consumes authenticated worker observations (slot, metres, powered, harmed, seconds). The worker must submit observations at intervals of at most one second. It must report lost lock even if no target is selected. Completed receipts are idempotent. The tests use a simulated worker. The standalone Unreal journal and online worker journal are separate paths. A networked end-to-end flight and reconciliation of pilot standing are outstanding.

Offline checks include tests/traffic_stop.py for mission admission, progress, re-acquisition, non-payment on failures and receipt replay, plus tests/traffic_stop_sim.cpp for fixed-step pursuit and timing boundaries. The latter exercises idealised motion, without Unreal flight physics.
