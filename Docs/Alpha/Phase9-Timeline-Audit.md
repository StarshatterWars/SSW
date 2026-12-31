# Phase 9.1 | Universe and campaign persistence audit

31 December 2026. Source baseline d3753fb9e. Read-only review of SSW source and an isolated Linux build. No inspection or modification of Netherlands data.

## Findings

| Owner | Current behaviour | Consequence |
|---|---|---|
| EconomyServer/src/main.cpp | One process owns a World, a Universe, one heartbeat and a projection deque. Linux locks per user and state directory. Commands, projections and reads share that world. | Multiple state directories allow separate restarts. They do not provide simultaneous hosting or party membership. |
| EconomyServer/src/economy.cpp | Schema 1 economy.json contains a checksummed payload, worldId, clock, revision, stock, jobs, journeys and command receipts. A live marker guards against rolling back settled receipts. World::execute checks worldId when supplied. | Preserve the current world ID for Freeverse. Require explicit scope for new requests before lookup, including reads and cached responses. A copied checkpoint is still the original world. |
| EconomyServer/src/authority_handoff.cpp and game_bridge.cpp | Bootstrap imports UE economy and traffic while retaining the destination world ID. Some identifiers derive from worldId. | Bootstrap from a clean campaign scenario. Never import a player's current Freeverse stock, escrow or rewards. |
| EconomyServer/src/universe.cpp | Orbital samples and the mining day use UTC. The economy advances on a separate elapsed clock. | Separate files alone cannot freeze a campaign's orbits or stop daily resets. |
| Source/StarshatterWars/System/FractalVerseSubsystem.cpp and FractalVerseState.h | LocalUniverse has separate UE checkpoints with pilot, hull, economy, traffic, receipt and time data. | A UE instance must be a projection or a leased writer for a given domain. Never restore local traffic over a newer authoritative revision. |
| Campaign/CampaignSlotSave.cpp and Game/CampaignSaveGame.cpp under Source/StarshatterWars | One slot helper uses campaign name, another uses player ID and filename. Neither encodes a shared campaign run. | Inventory both on import. Keep originals, record provenance and never auto-merge equal titles or overwrite personal progress. |

## Recommended contract

Keep one service and one shared read-only catalog per version. Resolve a session on the trusted server to a timeline. Do not allow clients to provide paths. Use server-issued IDs, never mission filenames or host names as identity.

- Freeverse keeps the existing world ID and remains continuously active. Old unscoped sessions stay Freeverse-only. Preserve the existing checkpoint path initially.
- Solo and co-op use a new ID per run of a campaign. Store one authoritative branch for the whole party. Record campaign ID, scenario version, parent checkpoint, membership, roles, story decisions, mission cursor, casualties, fleet orders, balances and receipts. Seed original hulls from the campaign OOB. Refer to a ship by (timeline ID, hull ID). Never merge campaign ship destruction, cargo or territorial changes into Freeverse.
- Arena sessions have no persistent world authority. Account cosmetics and separately authorized achievements can cross modes. The default proposal keeps credits, promotions and material rewards inside their timeline.
- Keep static catalog records shared. Store only mutable campaign differences and checkpoint inactive runs. Maintain a separate projection cache, revision counter, persistence health, writer lock and heartbeat per active timeline. Scope every command, lookup, retry, snapshot and subscription. Cache keys include timeline ID, catalog version and revision. Requests presenting a different scope fail before any write.
- Persist a campaign simulation instant and tick only while active. Derive orbital positions, weather, mining day and mission timers from that instant. Preserve real UTC for audit timestamps and lease expiration. Suspend on last disconnect after a grace interval. On restart, resume from saved simulation time, without adding downtime.
- The service owns the save. The leader can advance the mission. A designated deputy can take over on disconnect after the old lease expires. Otherwise pause at a safe boundary. Renew authority with a monotonically increasing generation. Reject stale writers. Reconnect with a fresh snapshot.
- Guests can join with a campaign-issued ship at the party's story point. Preserve their solo saves. Offer opt-in story credit only for matching mission and prerequisite choices. Store personal credit independently of the group's world state. Use a durable completion ID per mission attempt and a unique receipt per eligible pilot and reward. Replaying a debrief or restoring an older branch must not create a second payout. Keep transferable awards in a ledger outside rollback scope.

Example: Orion can be damaged in a group's Solus campaign, intact at Janek in a solo save and deployed elsewhere in Freeverse. Two pilots in the same Solus run must see the same damage and orders.

## Offline evidence

WSL Ubuntu, g++ 15.2, C++20, a single production binary on loopback, no rendering. From the project root, using an existing UE test fixture and a fresh temporary build folder:

~~~sh
set -eu
out=$(mktemp -d)
for unit in timelines universe economy external_trade authority_handoff game_bridge main; do
  g++ -std=c++20 -O0 -Wall -Wextra -Wpedantic -Werror -IEconomyServer/include -isystem EconomyServer/third_party -c EconomyServer/src/$unit.cpp -o "$out/$unit.o"
done
g++ "$out"/*.o -pthread -o "$out/FractalEconomy"
for test in universe_tests timeline_audit; do
  python3 "EconomyServer/tests/$test.py" "$out/FractalEconomy" Content/GameData Saved/Automation/EconomyWireFixture.json
done
~~~

- universe_tests passed readiness, authentication, catalog, orbital samples, 64 reads and restart. It saw 21 systems, 165 bodies, 167 regions, 23 fields and 1,168 rocks. This is not a 64-player load test.
- timeline_audit passed seven sequential service starts. Fresh seeds produced three different world IDs with one catalog version. The same Jarnell rock and command ID yielded independent balances of 75%, 50% and 25% after restart. Foreign mining requests were rejected. Identical retries returned their original receipts.
- Cold migration retained identity. Mining the migrated copy down to 50% left the original at 75% on rollback. This is an offline rehearsal before external transactions. Never run both copies as live writers or roll back settled transactions without reconciliation.

## Next implementation gate at the time of the audit

Introduce a server-owned timeline registry and scoped session routing first. Prove two simultaneous branches and two clients sharing a branch. Test cross-branch reads and writes, clock suspension, lease loss, double debrief, interrupted saves and old-client compatibility in WSL before any live migration. The audit does not implement multiplayer or modify production runtime behaviour.

## Implementation follow-up, 31 December 2026

[Native routing and WSL test procedure](../../EconomyServer/CampaignSessions.md). One service hosted Freeverse, a solo run and two co-op runs of the same campaign. The leader and wingman saw the same Jarnell balance. The second party saw its own balance. Simultaneous identical mission completions advanced one step. Rejoining replaced the previous token. Disconnecting the final member stopped the clock at 120 seconds while another branch remained active. Restart retained progress and membership but invalidated sessions. A deliberately corrupted campaign failed closed. Freeverse and the second campaign remained usable.

Remaining boundaries include connecting Unreal careers, authoritative scenario selection, cross-timeline reward policy, deputy succession, fleet orders and casualties. No live rollout was performed.
