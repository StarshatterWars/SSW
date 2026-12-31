# FractalEconomy native service

## Permanent asteroid fields

Stage `Galaxy/asteroid_fields.json` with the galaxy. Layout 1 stores each rock as [x, y, z, mass] in region-relative metres and kilograms. Preserve field IDs and array indices across releases. A region rename changes the lookup key only. Keep original seeds as migration provenance. The server and offline game use the same baked rows. Temporary training fields are separate.

Authenticated system reads include region orbit, inclination, asteroid profile and static layout. All orbital inclinations and body tilts in system snapshots are **radians** (`inclinationRad` and `tiltRad`). The importer converts authored planet and moon inclinations from degrees once. Axial tilt and region inclination already use radians. Clients consuming the previous degree-labelled fields must update their readers. Body and region `systemPositionM` share one stardate and system origin. Region `periodSeconds` describes a circular orbit relative to its parent. The unit change preserves the historical topology hash used by campaign and mining records. The response also includes `asteroidDay` (UTC day number) and `beltRemaining` keyed by field ID then decimal rock index. Missing entries mean 100% remaining. On the first read after midnight the previous day's changes no longer apply. The first accepted extraction of the new day replaces the old changes. This does not reset industrial mine inventories.

Only a trusted simulation authority should send `extract_asteroid` with a unique command id, worldId, catalogVersion, asteroidDay, fieldId, rock, expectedRemaining and fraction of the original deposit. Serial execution rejects stale competing claims. Retry the same command with its original id. Never grant cargo based solely on a repeated receipt. This command records depletion only. It does not validate a mining beam or award player cargo. Player mining still requires a trusted gameplay bridge before enabling shared extraction in production.

## FractalVerse gate network

Deploy `Galaxy/farcasters.json` alongside `Galaxy/galaxy.json`. Each row names one physical endpoint. Its reverse row identifies the other end. The server verifies all cross-system edges against the authored regional links, checks return routes and rejects a disconnected network. Local connections must lead to an authored system gateway without crossing a system boundary first.

Authenticated `GET /v1/universe` includes the endpoint list when the caller's catalog version differs. A system query returns its local endpoints and each region's shortest local distance in `hopsToSystemGate`. Follow any name in `towardSystemGates` until the distance reaches zero. At that point `gateDestinations` lists the authored intersystem exits. These routes describe infrastructure. Temporary damage or loss of power can still block a crossing in the simulation.

The initial network preserves 37 local roster pairs and 37 intersystem pairs. Another 113 local pairs connect the remaining regions using orbital distance and a preference for less crowded junctions. New positions and placements replacing zero coordinates are design estimates in map metres. The same catalog ships with Free Mode for offline startup. The client caches the authenticated catalog for subsequent setup. The service does not persist individual gate damage or run the flight simulation.

Run `python3 tests/universe_tests.py <FractalEconomy> <GameData> <EconomyWireFixture.json>` from EconomyServer. The test uses disposable state and verifies every ordered regional route, local gateway guidance, authentication, concurrent reads and restart.

Standalone C++20 process; no Unreal Engine, renderer or level required. Build with `pwsh -File EconomyServer/Build-Server.ps1`. CMake requires Visual Studio C++ tools and Python for isolated lifecycle tests. The script builds/tests before staging a uniquely named package under Build/EconomyServerStaging; it does not publish or replace a live game.

Run `FractalEconomy.exe --data <GameData folder> --state <private persistent folder> --port 17881`. HTTP binds loopback only. A Windows session-wide mutex rejects another authority even on a different port or state directory. Commands/snapshots require the process-generated authority.key through X-SSW-Authority or Authorization: Bearer. Never log or publish this key. The process is independent of launcher lifetime; authenticated POST /shutdown checkpoints before exit. Native scheduled work runs on one thread; HTTP work is serialized against it.

Catalogs: SSW cargo, multi-output recipes, facilities, finite background mines, authored galaxy links and market/fee data. Scheduled manufacturing reserves output space; freight reserves stock/buyer funds before pickup and credits the destination only after unloading. Base prices and tax constants come from SSW; included GST uses SSW rounding. Full live price-policy parity is not established yet. No CCP server code or EVE balance values are included. Vendored MIT dependencies are pinned with hashes in third_party/manifest.json.

Persistence uses checksummed, flushed atomic replacement with a previous-generation backup. Corrupt current data recovers the previous complete generation; both corrupt fail closed without resetting inventory. Request receipts survive restart. Checksum detects accidental corruption; it is not an authenticity signature. Persistence failure suspends mutations. The service advances only while running; wall-clock offline catch-up is not implemented.

## Live integration boundary

Player-owned ships, equipment, cargo, skins, skills and wallets remain in the player record. They do not need migration into this NPC economy service. The native external-trade API prepares NPC stock/budget/capacity, settles once against a durable player escrow reference, returns persistent receipts and cancels or expires abandoned reservations. It never creates a native wallet for the external player. Exact original requests are retained with receipts; another command cannot reuse an ID.

These trade endpoints currently trust a local player adapter. The supplied escrow ID is a recovery reference, not cryptographic proof of funds. Public multiplayer needs authentication/authorization from a trusted player/gameplay service; do not expose the loopback key to untrusted clients or call this an online security boundary.

The service supports `--await-bootstrap`: a new instance stays idle until a valid NPC-only native snapshot is checkpointed by `bootstrap_npc`. Activation pins its world ID and original handoff payload; another handoff cannot overwrite the world. An activated instance resumes the same checkpoint after restart. Windows also fences the NPC writer separately from the service process, so standby can coexist with the old game without advancing another economy.

The game has persistent player escrow and reconnect reconciliation, but UE-to-native NPC snapshot conversion and the ongoing read model remain unconnected. Live cutover stays disabled. The launcher may autostart a hash-verified standby package; that is not evidence that the live game has migrated. Neither standalone test success nor protocol activation tests establish full live-client parity.

## Verified tests

Native catalog/inventory/job/freight checks include six simulated hours, midpoint save/restart parity, idempotent purchases, included GST rounding, rejected mutation rollback and two-generation recovery. Loopback lifecycle coverage includes authentication, duplicate instances, alternate-port duplicate rejection, retained NPC budgets and prepared trade receipts, key rotation and graceful restart. Uses temporary test-owned directories and no real pilot saves.

## NPC guild repair projects

The trusted local gameplay authority sends guild commands through the existing command endpoint. Use the same world ID and command ID when retrying after a lost response. The authority resolves the actor identity before sending the command. Keep the service key on the authority host.

| Action | Fields in addition to `id`, `worldId` and `actor` |
| --- | --- |
| `create_npc_guild` | `guild` (a stable `Guild/...` ID) and `name`. The actor must own an existing NPC wallet and becomes the guild leader and sponsor. |
| `set_guild_member` | `guild`, `member` (a stable NPC or pilot ID), and `role` (`Member`, `ProjectManager`, or `Removed`). The guild leader performs this action. |
| `fund_guild_repair_project` | `guild` and `journey` (the native ID of an existing repair shipment awaiting pickup). The leader or project manager reserves the standard 250-credit hauling reward from the sponsor wallet. |
| `cancel_guild_repair_project` | `guild` and `journey`. The leader or project manager can refund the reserve before pickup. NPC departure or loss before a player claims the booking also releases the reserve. |

Pilots use the same repair freight pickup and delivery commands. A successful delivery updates the depot, records the guild contribution and consumes the reserve with the existing payout receipt. The player save applies that receipt through its existing repair freight reconciliation. The trusted snapshot exposes guild memberships in `guilds` and project records in `guildRepairProjects`, keyed by native journey ID.
