# Regional dedicated workers

Run one Linux supervisor with a private root per local universe adapter. The
adapter must point to an already running loopback universe service and provide
services.json, authority.key and regional.key. Never put those credentials in
a client route file. The supervisor does not start the game launcher, connect
to the hosted service or register a public server.

    umask 077
    python3 -B Tools/FractalVerse/region_pool.py /path/to/LinuxServer/StarshatterWars/Binaries/Linux/FractalVerse /path/to/adapter /path/to/pool

The trusted session router supplies the complete desired set by atomically
replacing demand.json in the pool directory. Use the actual worldId from
/v1/universe and canonical region names. For example

    {"worldId":"<worldId>","regions":["Janek","Jarnell"]}

Keep a region requested while admission or combat recovery is pending.
Remove it when no further admissions are needed. An empty regions array
allows all idle workers to drain. A missing or malformed file suspends
routing. It is not an instruction to stop the fleet. routes.json maps ready
regions to worldId, instance UUID and loopback UDP port. Resolve again on
reconnect because a replacement can have a different port. Never cache a
route past worker exit. Never share a pool root between campaign timelines.

The pool defaults to four concurrent processes starting at port 17900.
Demand above capacity waits. Use --capacity, --first and --grace to adjust
limits. A worker publishes its assignment, process ID and instance in
status.json. An idle region leaves the route list and saves before exiting
after 60 seconds. Active pilots, outstanding tactical leases and unavailable
lease checks prevent normal retirement. The server rechecks occupancy in
the game thread. SIGTERM to the supervisor is an administrative shutdown
of all owned workers, independent of idle policy.

## Offline acceptance

From the SSW root in WSL with a built Linux Development target, matching
cooked LinuxServer content and disposable EconomyWireFixture.json

    python3 -B EconomyServer/tests/region_pool_test.py
    export SSW_REGION_STAGE=/path/to/LinuxServer
    python3 -Bu EconomyServer/tests/packaged_fleet.py --managed /path/to/FractalEconomy /new/results/directory

The managed test stages Binaries/Linux/FractalVerse with the cook's libraries
and content. It uses real server processes and real lease time. The development
fleet probe supplies deterministic damage and submits versioned commands.
The test drives demand and signals the probe. Production matchmaking, automatic
fleet selection and live weapon combat are separate from this test.

## Launcher-managed Freeverse regions

Use matchmaker.py instead of region_pool.py for automatic admission. Run it
as the same Ubuntu user as the WSL bridge, with a private loopback adapter.
It exclusively owns the pool and reads no demand file.

    python3 -B Tools/FractalVerse/matchmaker.py /path/to/FractalVerse /path/to/adapter "$HOME/.local/state/ssw/fractalverse/pool" /path/to/regions.json

Example regions.json (replace the world ID with the local universe ID)

    {"worldId":"<worldId>","regions":{"Jarnell":null,"Janek":[]},"first":17900,"capacity":4,"grace":60}

A null policy selects the region's supported active carrier groups, battle
groups and destroyer squadrons on hold. A list selects only matching formation
IDs. An empty list requests a region without fleet handoff. Capacity bounds
simultaneous workers. Grace is the idle interval in seconds.

In launcher.json set UniverseServer.UseWslUbuntu to true, RegionalWorldId to
the same ID and MatchRegion to a configured region. Leave MatchRegion unset
to keep existing fixed-endpoint behavior. Join Flight holds a local socket
reservation for the lifetime of the game bridge. The first admission waits
for a UE fleet snapshot and universe acknowledgement. Checkpoints renew
every 15 seconds. After a crash request Join Flight again. A replacement must
wait for the previous lease to expire before acquiring the last committed
state. Uncommitted changes since that checkpoint can be lost.

The local socket is private to the Ubuntu account. This adapter does not
expose a public endpoint or provide internet player authentication. Keep
campaign timelines separate. Run the offline integration check from the
checkout with SSW_REGION_STAGE pointing at the matching LinuxServer cook.

    python3 -Bu EconomyServer/tests/live_match.py /path/to/FractalEconomy "$(mktemp -d)"

### Catalog authority

The universe server is the source of the master OOB, agent definitions and skill catalog.
The supervisor reads /v1/universe/definitions on startup under both local
credentials and checks the world ID. Restart the supervisor after changing
the server catalog. Managed Freeverse sends the same authored records to
the worker and launcher. The Windows bridge materializes them in a temporary
directory for the game and removes it on disposal. No player journal, secret,
live fleet positions or combat reports are included. The private Ops endpoint
is separate. The worker receives live hull state only under a versioned lease.
Neither a launcher cache nor a client-edited file can submit fleet changes.

Existing campaign selection, offline files and saves retain their behavior.
Campaigns 02 through 05 have 20, 11, 17 and 17 explicit group references
before expansion. Campaign 01 has no initial combatant list. For any future
campaign subset migration, preserve the Dantari file context for FREIGHT
3000 and WAR_PRODUCTION 3000. Both have Unknown as their authored EmpireId.
Do not infer absence from that field or reseed destroyed ships on load.

Managed sessions require skills.json, skillbooks.json, advanced_skillbooks.json
and training.json in the universe data directory under Skills. The supervisor
checks that both book lists cover the same unique skill IDs and that all ten
level durations exist. Any inconsistency prevents a new managed session.
This transport does not migrate pilot skill ownership, queues or journals.
Run live_match.py with --clean-return to exercise the normal release path.
Omit that switch to exercise lease expiry after a forced worker loss.

### Manufacturing

Managed sessions also require Cargo/cargo.json, Cargo/recipes.json and
Production/{facilities,factories,blueprints,blueprint_services}.json from
the same server build. The broker and launcher write only those known
relative paths. The service still validates and processes its supported
manufacturing jobs. Publishing definitions does not transfer ownership of
individual originals or copies, move research progress or change job state.
Use the matching launcher, worker and server together. An incomplete set
of definitions prevents admission rather than mixing catalog revisions.

### Freeverse pilot registration

The account key is EOS followed by a colon and the lowercase 32-hex Connect
Product User ID verified by the dedicated server for its configured product,
sandbox and deployment. Names, launcher parameters and raw Steam IDs are
never proof. A linked Steam login returning the same PUID can reopen an
existing pilot. Initial legacy disk import requires the verified Epic slot.
Do not grant a fresh career to resolve a missing Steam association.

Managed workers use the private supervisor mailbox. Keep the entire worker
world directory, service keys, PilotImports backups and service pilots
directory inaccessible to clients. Back up these directories together.
The supervisor submits only the validated career and pilot ledger to
/v1/universe/pilot on loopback. The service requires both authority headers.
The banned field defaults to false and is informational only. Registration
and migration cannot set it. The registration receipt is immutable and scoped to the Freeverse world.
It records the opening balance once. It is not a second spendable wallet.
Current progress still lives in the dedicated checkpoint. A different
checkpoint must fail closed until a separate ownership transfer is implemented.

The matchmaker config accepts pilotPolicy. Default existing only opens
pilots already in both stores. Use migrate for an import window with
operator-staged copies in the worker world's LegacyImports directory.
Use register only for confirmed new accounts. These policies are mutually
exclusive. An invalid or unavailable save never falls back to a fresh grant
in migrate mode. The serialized request ceiling is 16 MiB. After an interrupted
commit retry with the same worker checkpoint and unchanged staged files.
A conflicting record needs operator investigation. Never delete the source.
The registry defaults to offline testing. Setting verifyEOS to true allows
the dedicated process to use its configured EOS environment.

Run from the project root in WSL with a current Linux dedicated binary and
matching staged content. Both processes use disposable directories.

    python3 -B EconomyServer/tests/pilot_registry.py /path/to/FractalEconomy

The development fixture uses a synthetic identity after the identity boundary.
It cannot authenticate a client. No external sign-in or production save is used.
