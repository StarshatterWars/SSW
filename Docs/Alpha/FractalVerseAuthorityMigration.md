# FractalVerse authority migration

Started 20 November 2026 after the owner committed and tested Alpha 5 preparation build 20261120-073846Z.

## First slice

- `FFractalVerseAuthority` owns a native world independently of pilot saves, levels, actors and mission lifetimes.
- Validated cargo commands require trusted server access, docking, ownership, available stock, capacity and the current revision. Clients cannot supply an owner or docking authorization.
- Successful commands retain an immutable request fingerprint and receipt in the same checkpoint as inventory. An identical retry succeeds without another transfer; changed or cross-account reuse fails.
- Two checkpoint payload slots and committed indexes retain a previous generation. Hash verification happens before save-game deserialization. Incomplete indexes are ignored. An invalid latest payload falls back to the previous coherent generation. Existing unreadable worlds are not replaced by defaults.
- The runtime owns an exclusive OS-backed writer handle for its save directory. Persistence failure suspends stepping and cargo acceptance until saving recovers.
- Existing mining, production and freight controllers advance the server world without a mission. The freight graph comes from native galaxy systems, authored sectors, facilities and OOB endpoints. No display ships are required for abstract delivery.
- UE owns the connection and RPC transport. A dedicated controller sends a bounded status read model to its owning local client. No public session registration, arena lobby or EOS advertisement is used.

## Explicit limits

This is an opt-in foundation, not the completed Phase 5 migration. Normal Start Game still uses the verified career path. Use `-SSWFractalVerseServer` or `-SSWFractalVerseClient` for the isolated path; the FractalVerse server target selects the server role automatically. Existing StarServer behavior is unchanged.

The first networked projection contains status only, not the full economy or flight scene. Cargo RPCs deliberately reject requests until a trusted server pilot/ship/docking binding is implemented. Core cargo validation is exercised by native tests. No client-supplied inventory, owner, wallet, price or dock flag is imported into the authoritative world.

Authenticated pilot import and ownership, filtered inventory/market projections, UI command migration, flight and mission authority, launcher lifecycle, reconnect/retry UX and source-built dedicated-server packaging remain open. The existing pilot saves must not be silently replaced by the new universe. Custom 256x256 avatars are a separate planned Phase 5 task.

The first checkpoint is synchronous and intended as a correctness gate; staged major-area persistence and asynchronous serialization must be measured before scale-up. The receipt store currently stops accepting new cargo requests at 100,000 entries instead of evicting retry protection. This needs an archival policy for long-running servers.

## Verification

- `Starshatter.FractalVerse.Commands.OwnershipRevisionAndRetry`
- `Starshatter.FractalVerse.Persistence.InterruptionAndRecovery`
- `Starshatter.FractalVerse.Simulation.WithoutPlayerOrLevel`
- `Tools/FractalVerse/smoke_local_transport.py`: editor-hosted dedicated server plus separate receive-only client, with an isolated save directory; checks increasing confirmed revisions and a graceful server checkpoint.

The editor-hosted transport check does not substitute for building and testing the FractalVerse dedicated executable with UE 5.7.4. Both network peers must use compatible engine/network versions.

Transport follows Unreal's owned server/client RPC model: https://dev.epicgames.com/documentation/en-us/unreal-engine/remote-procedure-calls-in-unreal-engine

## Owner decisions added during the first slice

- Universe time is strictly server-owned. GMT initializes the calendar with the existing 2228 epoch, a 200-year shift and a minimum start year of 2228; the save retains both universe elapsed seconds and the server UTC anchor. Restart advances that clock from elapsed server UTC; it never rewinds on a backward wall-clock adjustment. Simulation deltas, travel speed and client clocks cannot alter it. Clients show confirmed snapshots without extrapolating time locally. Native orbital time uses the same server snapshot.
- Player pause and travel acceleration are disabled. Escape opens a live menu without pausing the world; travel-speed mappings and campaign acceleration controls are retired. Internal loading/teardown presentation gates remain distinct from player controls.
- FractalVerse admits at most 64 clients, including a game-session cap and a PreLogin guard. EOS discovery/authentication will use the same cap when migrated. Arena caps remain separate.
- Main Menu gets an online badge and a server-status popup; the Player panel gets a Server tab. They expose live players, ping, uptime, revision, protocol, checkpoint availability and universe GMT, and stop claiming online when heartbeats expire.
- Launcher gets the same server indication and a Server tab. A configured healthy permanent server takes priority at startup; with no permanent endpoint, local startup requires an explicit request by default. It never substitutes StarServer. Once attached to a permanent universe, a disconnect must not silently create a different local world. Local authority persists beyond launcher closure; updates request a checkpoint and graceful shutdown before replacing files. Automatic game connection and complete pilot/session binding remain separate open gates.

All relevant mutable C++ game data belongs to the server. The UE client is an input and presentation layer: it may own camera state, interpolation, UI and visual effects, but cannot grant itself credits, cargo, ships, progression, mission outcomes, damage or time. This boundary must be verified on every migrated path before replacing the old career runtime.

## Dedicated executable verification — 20 November 2026

The actual source-built FractalVerse target passed the isolated transport test in `Tools/FractalVerse/smoke_dedicated_transport.py`: one separate editor client received revisions 22 and 24, an unauthenticated transfer was rejected, the server exited with code 0 and recovered the same universe at revision 25. Evidence: `Saved/Analysis/Phase5DedicatedTransportSmoke.json`. This is a receive-only transport test, not authenticated gameplay.

Use `/Game/Maps/Transition` for the packaged server; Unreal Entry was not included in the existing cook. Engine pre-exit saves before UObject shutdown; a late teardown cannot allocate save objects after UObject shutdown. Failed-map and normal restart probes exited without the previous assertion.

The source binary reported network compatible changelist 0, although its `Engine/Build/Build.version` declares 47537391, matching the installed client. Launcher `universeServer.compatibleChangelist` defaults to that verified value using Unreal's supported `networkversionoverride` setting. Engine protocol 43 and game-version checksum checks remain enabled; do not replace compatibility checks with an always-true override. Revalidate this value when changing engine versions.

## Identity and pilot boundary (in progress)

A controller submits an EOS Connect ID token, not a claimed balance, rank or profile. Only the EOS verification callback may bind its principal. The verified product, sandbox, deployment and product user ID must match; device-only identities are not accepted. Proofs are never logged or saved. One controller owns a bound pilot at a time; account views go only to that owning controller. Cargo access still requires server-owned ship and docking context and remains disabled until that context is migrated.

New server pilot records have account-specific wallet keys, Janus/Janek home defaults, a single 50,000-credit opening journal entry, and checkpoint durability before acknowledgement. Existing local career files are not uploaded, imported or overwritten by this first identity slice. Full progression/hangar migration, account logout/revocation, offline admission and live signed-in EOS verification remain required before changing normal Start Game.

Identity foundation validation: `Phase5IdentityFocused` completed six tests with zero warnings/failures. Both editor and dedicated builds passed. The final actual-server smoke (`FractalVerseDedicatedSmoke-20261120-203011`) rejected malformed identity and cargo requests, delivered increasing revisions, and recovered its universe after clean shutdown. A real signed-in EOS token has not yet been tested; the original career boot remains unchanged.

## Legacy pilot migration preparation

`FractalVersePilotMigration` now reads a server-selected account save through a read-only slot source, or directly from a trusted physical save directory. Physical reads deliberately avoid the development cooked-content sandbox. It validates the profile index, exact checkpoint slot names and all four same-generation areas, respects newer pilot revisions, and can explicitly recover a complete previous generation. An interrupted player transaction, an invalid only checkpoint, unsupported save version or changing source files blocks preparation. Sources are never repaired or overwritten by this reader.

The candidate retains the full source pilot/economy and mission-world snapshot for subsequent migration. Its separate career JSON preserves reflected progression, hangar/loadouts, skills, journals and settings while excluding world economy, traffic and legacy insurance-credit storage. Credits retain their original value (including zero); the existing one-time insurance-balance migration rule is respected without granting starter funds.

Staging creates an immutable content-addressed backup with verified source bytes, individual file digests and metadata committed last. Retrying identical preparation is idempotent; an existing damaged backup is not overwritten. The digest is an integrity check over trusted local files, not remote identity authentication.

`BindVerifiedPilot` now requires explicit `-FractalVerseAllowNewPilot` to create a new career through the prototype path. Without that opt-in, an unknown account must await migration; sign-in must not silently replace an old career with a new 50,000-credit wallet. Existing local career boot is unchanged.

Verified EOS metadata now selects the legacy slot server-side. Atomic promotion remaps account-owned cargo, reservations, contracts, jobs, blueprint proofs and receipts without copying the source NPC economy. Save failure rolls back the promotion before acknowledgement. No client RPC accepts a source path, slot or profile upload. A live Epic connection confirmed a 425,000-credit pilot using isolated copies of the installed saves; the original 17 files passed hash verification. Evidence: Saved/Analysis/Phase5LivePilotVerified.json.


## Ship-control migration (in progress)

FractalVerse now has a server-only ship-binding API, owner-scoped input RPCs, sequence validation, finite axis/throttle bounds, a 250 ms dead-man timeout and native object-lifetime observation. Client payloads cannot assign a ship or supply position, velocity, integrity or damage. Logout and identity expiry revoke control. Private ship views are read from server simulation objects.

Arena and FractalVerse share SSWNetworkShipControls for flight, primary fire, targeting and sensors. FractalVerse loads the same runtime-remapped single-player input contexts, not a separate keyboard layout. Ship physics, weapon cadence, projectile hits and damage continue to use SSW. Presentation, mission provisioning and persistent ship ownership still need integration before this transport can replace the career game; passing boundary tests does not establish playable flight readiness.

Verification: both installed-editor and source FractalVerse builds succeeded. All 13 final authority tests passed without warnings. The 37 selected authority/weapon/recovery cases pass when the two Niagara activation checks run with rendering enabled; legacy fixture/asset warnings remain. The actual dedicated executable passed separate-client transport and same-universe restart at revision25. These tests do not provision or fly a career ship. Evidence: Saved/Analysis/Phase5SharedFlightProgress.json.


## Provisioning and view integration (20 November, verification in progress)

FractalVerseController now derives from the existing network flight controller, reusing the original runtime-remapped single-player controls, streamed system scene, chase camera, visual ship actors, sensors, target MFD and miniHUD. All inherited server RPC entry points check the persistent controller's verified identity; client-supplied display names cannot overwrite it. GameMode now derives from AGameMode to match the reused AGameState. World startup uses spectator/no-pawn staging rather than a fake UE physics pawn.

The server selects the assigned or selected hangar hull from its own career JSON. It never invents a replacement for a missing/lost selection. Native PlayerShips records retain identity, position, orientation, velocity, equipment/loadout and damage condition in the existing world checkpoint. Separate resident and control maps allow reconnecting to the same live object; retirement/deletion revokes the control lease. A native mission context hosts the world without editing T1 definitions.

The isolated Epic-authenticated flight probe is development-only and does not bypass authentication. It requests ordinary flight/fire commands and measures the resulting native movement and replicated hit/damage state against a test drone. Do not record a successful flight until the live probe actually passes. Initial live startup exposed an AGameModeBase/AGameState incompatibility; it is corrected in the current rebuild. Engine/view-only assets are skipped on the dedicated server.


## Native hull bounds validation (2026-11-20)

All 115 ship-design rows now have `CollisionRadius` in simulation metres. `SSWDesignIngestion -MeasureShipHullBounds` spawns each resolved authored Blueprint in an isolated preview world, measures its hull mesh with the complete component/actor scale hierarchy, writes an audit report, updates `ships.json`, and refreshes `DT_ShipDesign`. It does not tick missions or change weapon balance. The native design registry uses this radius without constructing a server-side presentation actor. A zero value remains a backward-compatible fallback for older custom definitions.

`Saved/Analysis/Phase5MeasuredHullBounds.json` records each class, mesh, center, extent and radius. All non-collision catalog fields were checked unchanged after measurement. The full rendered regression passed 333 of 334 checks; the new bounds test exposed an isolated catalog setup dependency, now corrected. Its final focused rerun passed all four checks with zero warnings/failures, including all 115 native radii and JSON/table parity. The dedicated rebuild and authenticated live damage/reconnect test remain the final integration gate for this increment.

## Temporary Ubuntu WSL host

Only the local development profile enables `universeServer.useWslUbuntu`. Use the Ubuntu distribution with a non-root default user. The local launcher checks for an existing Windows authority before attempting startup. If a permanent universe URL is configured, its failure does not start a second world in WSL.

1. From the project root in PowerShell set `$env:LINUX_MULTIARCH_ROOT='C:/UE/v26_clang-20.1.8-rockylinux8'` and run `./Tools/FractalVerse/Build-Server.ps1 -ServerPlatform Linux -ArchiveRoot D:/SSW/Saved/FV64Linux`.
2. In Ubuntu install the resulting LinuxServer directory and Tools/FractalVerse/run_wsl.sh side by side in `~/.local/share/ssw/fractalverse/`. Make the script and StarshatterWars/Binaries/Linux/FractalVerse under LinuxServer executable. Stop the old instance before replacing a package. Keep `~/.local/state/ssw/fractalverse/world` across upgrades.
3. Publish a separate launcher with `dotnet publish Launcher/StarshatterWarsLauncher.csproj -c Release -o Saved/WSLLauncher`. Copy Launcher/launcher.localhost.json to Saved/WSLLauncher/launcher.json. This profile requires the local patch feed and an already provisioned Windows private economy link.
4. Start Saved/WSLLauncher/StarshatterWarsLauncher.exe. Opening the launcher leaves WSL idle. Choose Servers > Start or connect to FractalVerse to start or reuse the headless server on Ubuntu loopback UDP 17880. The monitor checks status.json for a fresh checkpoint. Closing the launcher leaves the server running. To exercise just this monitor twice, run `dotnet run --project Launcher.Tests/LauncherRecoveryTests.csproj -c Release -- --verify-wsl-universe`. This opt-in test starts or reuses the persistent development world.
5. Check server.log and link.log under `~/.local/state/ssw/fractalverse/` for failures. To shut down gracefully, close the launcher and write the current status.json instance value to shutdown.request in the world directory. Wait for status.json to disappear and the instance lock to release.

The private TLS client uses the provisioned Windows certificates and a WSL-only bearer. It checks the remote world identity and NPC checkpoint before launching Unreal. No local economy process is required. The 64-client limit is a configuration value. These startup checks do not validate load capacity or UDP gameplay from Windows across WSL NAT.

## Local practice flight and load verification, 2026-12-18

The development MSI is built with `Launcher/New-LauncherInstaller.ps1 -LocalFlight -LauncherConfig Launcher/launcher.localhost.json` and the normal WiX and version arguments. Keep this laptop-only build off the release feed. The public build has neither this practice configuration nor package probe commands.

On this laptop the dedicated package and run_wsl.sh live side by side under ~/.local/share/ssw/fractalverse/smooth. The launcher passes --practice and reads ~/.local/state/ssw/fractalverse/practice/world. Pre-stage a copy of the verified legacy fixture in practice/legacy with owner-only access. The service validates Epic identity before importing. Keep certificates, pilot files and worlds outside Git. The Netherlands economy runs externally.

The separate development client is under %LOCALAPPDATA%/Fractal Dev Games/SSW/FlightClient. It uses the release Engine and Binaries layout, the rebuilt Win64 game executable and build stamp, and directory junctions for Paks and Movies from the installed build 20261217-164629Z. This is an incremental client test. The old content lacks eleven Orion tug and gear assets. Re-cook all content before release. The EOS friends overlay reported an error, but pilot login succeeded.

After the server reports a ready checkpoint, open Servers and choose Join practice flight with Epic. Practice uses Basic Profile with the Epic social overlay disabled. Keep the launcher running during play. The loopback UDP connection is private to that game session. No mouse events or flight commands are scripted in practice. The standard play buttons retain the installed game. The controller currently assigns a ship after authentication. Ground boarding and on-foot replication remain outstanding.

### Test evidence

- The launcher package probe uses --verify-universe with a mode, output directory and package root. Use manual for practice on UDP 17880. Use flight, mouse or lag against the separate --flight-test server on 17883 with an isolated fixture under ~/fvcheck/legacy. The flight test can change the test ship and target, so use fresh state for comparisons.
- Focused native 1920x1080, 90 FPS cap, three seconds warmup followed by 18 seconds with a pilot and one target. The local run delivered 1383 frames at 76.84 FPS, 99.64% within 16.67 ms, p95 14.86 ms. With the rebuilt Linux server and built-in relay, UE reported 80–160 ms incoming delay and 5% incoming loss. The second run delivered 1431 frames at 79.50 FPS, 99.51% within budget, p95 13.80 ms, max 67.18 ms. Both verified firing, damage and replicated heading changes. These runs do not measure a full fleet battle.
- The earlier isolated capacity run used load_server.sh with the Linux package root, loopback.py on Windows, and wsl_capacity.py with the WSL world UNC path and installed Windows game root. Start with a fresh load/world directory (the script refuses to overwrite one). The launcher started 64 headless guest processes. All stayed connected for 60 seconds with 30–31 revision updates each. No authenticated pilot combat or live economy work was simulated. This preceded the final server timer change.

## Real missions and the galaxy, 18 December 2026

Run python Tools/FractalVerse/mission_catalog.py --mission 3001, then repeat with 2252. This offline audit reads authored Story rows in the numbered campaigns and nested body regions. The story importer in StarshatterGameDataSubsystem.cpp sets PlayerMission during ingestion even where raw displayType says CutsceneOnly. Scenes, dynamic templates and separate training missions are outside this count. Catalog paths use directed system links, without rank, fuel or access restrictions.

The 28 story rows cover 14 systems. From Janus, 1 is local, 15 are one jump away, 5 two jumps, 4 three jumps and 3 four jumps. Design names, assigned player slots, system/region pairs, named instruction targets and carrier references resolve. The source catalog contains 21 systems, 165 stellar/planet/moon records and 166 nested region records. These are source counts, not observed live objects.

### Before the Phase 7 regional update

- FractalVerseSubsystem.cpp, EnsureFlightWorld and Provisioning path. First use creates an empty Mission named FractalVerse Live Universe. Existing flights check the requested system against that initial mission. Provisioning recreates the saved or selected hull. No story ID, order list, success condition or debrief is supplied through this path. A probe target cannot establish mission completion.
- CapturePlayerShips saves the current region but leaves the originally provisioned system unchanged. A cross-system transfer could create a mismatched pair on restore. Validate both before switching control and checkpoint the pair together. No live transfer reproduced.
- SSWRuntimeSubsystem.cpp, GameLoop. Dedicated servers step the simulation when a mission exists and call PublishGalaxy before returning. They bypass the standalone Galaxy::ExecFrame focus cadence. SSWSessionLobbyGameMode.cpp, PublishGalaxy rebuilds a replicated position array for all runtime systems, bodies, satellites and regions at most twice per second. Array construction does not measure actual network bytes.
- StarshatterEnvironmentSubsystem.cpp, TickEnvironmentTime reads FractalVerse status in whole seconds. Server Status also enumerates pilots and formats names. Separate a cheap clock read from roster construction before scaling. FractalVerseSubsystem.cpp starts from host UTC, then uses WorldUtc when positive and otherwise host UTC. SynchronizeClock ignores backwards time. Test a stale heartbeat and host skew before assuming the external clock always governs. EconomyAuthority.cpp prevents local economic advancement in cooked service mode.

### First two isolated acceptance tests

1. Campaign 3, 3001, Janus / Janek. Bind one existing pilot to Vanguard. Resolve the Orion carrier and escorts against the shared order of battle before creating anything. Assert two Falcons, one Orion, one Courageous, one Asher and three Vipers by authored role. Verify defend, intercept and strike orders. Exercise both carrier survival with attackers defeated and carrier destruction. Require one final result and one debrief per participant across reconnect. Ending the sortie must leave unrelated pilots flying.
2. Campaign 2, 2252, Solus / Solus. Keep another pilot in Janus. Transfer once, checkpoint, reconnect and verify exactly one owned hull at the destination. Resolve two Falcons, a Courier and two Wolves. Check that neither pilot loses their region or contacts when the other finishes. Capture actual per-connection galaxy bytes and server time before introducing interest filtering. Keep StarServer, live career saves and the external economy out of this test.

### Phase 7 regional update

The FractalVerse save path captures the owning system from the same SimRegion as the region name. During handoff the checkpoint retains its last complete location and local motion while still recording damage. This change uses the existing save fields. It does not infer a destination for an already inconsistent offline checkpoint.

The server groups validated pilots by the actual region of their assigned ship. It builds one detailed ship and projectile snapshot per occupied region, using the existing 0.1 second interval and event wakeups. Each player controller replicates its snapshot to its owner. Additional pilots in one region still incur snapshot copies and network serialization. Work to simulate the ships themselves is independent of these subscriptions. Arena matches retain shared game-state replication.

Both ends of a FractalVerse flight need the updated build and a matching galaxy catalog. The client uses the system from its local frame, and the server uses the active simulation region. The environment reads only the synchronized whole-second clock, without assembling the pilot roster. On a changed second or focus, the existing Galaxy cadence updates the current system and staggers background samples. Distant positions can be evaluated analytically between samples. The previous full orbital array is skipped in FractalVerse. This does not implement multi-system mission hosting or change economic authority.

For validation, run the Starshatter.FractalVerse and Starshatter.Universe editor tests. RegionalInterest exercises grouping with 64 synthetic subscribers in two same-named regions, not 64 connections. For a subsequent manual network test compare 64 pilots together against 32 in each of two regions. Check bandwidth per connection, game-thread p95, contact removal on transfer, projectile visibility and orbital agreement at the same timestamp. Confirm no global orbital array is delivered. Verify loss of authentication clears local contacts. Use a matching server and client before measuring.

### Multiple systems in one simulation, 20261218-142236Z

A later pilot can resolve a different system and region in the existing simulation. The lookup validates both names against the native destination before provisioning. The per-pilot frame selects the client map. Additional regions with a network pilot get one full physics pass per simulation frame, independent of the background queue. The original active region still runs every frame. The current catalog has unique region names, a requirement of the name-based ship factory. The catalog check also verifies map presence and directed reachability.

The editor fixture resolves two concurrent native regions without changing camera focus and rejects a mismatched pair. It does not simulate actual cross-system jumps, replicated combat or a loaded map switch. Those require a matching client and server run. Neither authored campaign execution nor a second economy writer was introduced.

### Proposed economy boundary

FractalEconomy currently reads galaxy.json system links in EconomyServer/src/economy.cpp and supplies serverUtc, world identity and revision through the status heartbeat. Keep the geometry and orbital parameters in versioned local catalogs. An extension could expose a world ID, catalog digest, revision and changed system IDs, with per-system summaries for faction control, facility availability, trade and abstract NPC journeys. Replicate only information a pilot is entitled to see. Fetch summaries asynchronously on entry or map demand, prefetch adjacent systems and request a fresh snapshot if revisions are missing. Retain the last good view marked stale during a disconnect.

For a ship entering a live region, use one persistent hull ID and a durable transfer receipt. Suspend abstract movement before the live simulation assumes ownership and return the hull condition and destination once on departure. Keep pilot authentication, flight, projectiles and collisions with FractalVerse. Keep the economy service behind a trusted server adapter. This proposal makes no change to the deployed service.
