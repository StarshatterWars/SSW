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

## Future traffic inspection

A separate inspection objective would need the worker to verify a scan against a specific NPC cargo manifest, identify an offender before authorizing interception and record cleared civilians, escapes and civilian damage independently. Resolve the outcome before issuing a single reward. Do not flag ordinary player freighters or award kills merely for carrying cargo.
