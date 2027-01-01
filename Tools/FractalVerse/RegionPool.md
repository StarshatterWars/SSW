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
