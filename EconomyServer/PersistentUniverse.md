# Phase 9 persistent universe

## Ownership and coordinates

Freeverse uses the service clock. Campaigns use their own epoch plus elapsed simulation time and store their own formations, losses and mining state. Never replay a regional receipt into another timeline. The service binds to loopback. Regional operations require both the ordinary authority credential and X-SSW-Regional. Campaign operations additionally require a joined session.

The immutable site catalog is versioned separately from the orbital topology. Sites expose region offsets or rotating body-fixed coordinates in metres. Terrain anchors without coordinates and warehouses without authored offsets are approximate. Ownership, repair totals and damage are stored separately. PersistentRow retains the original OOB key after a label or number change. Preserve it when editing existing groups. The migrations are listed in [Formation-Migrations.csv](../Docs/Alpha/Formation-Migrations.csv).

## Fleets and losses

Use fleet_view with a region for local hulls and hulks, other traffic in that system and remote formation counts. Omit the region for summaries. This is a trusted worker view. Apply player intel rules before exposing contacts.

fleet_order uses timestamped smooth routes and paired gates. handoff offers a stationary formation for 30 seconds. accept_handoff grants 120 seconds of control. combat_checkpoint renews the lease. return_fleet hands control back. After timeout cancel_handoff releases the last confirmed state. Each mutation needs the current version and a fresh command ID. Retry with exactly the same payload.

Report damage 1 and the actual region-relative positionM on the affected hull. Default terminal status is destroyed. An explicit hulk retains its manifest at the loss position. The server removes casualties from the active formation and keeps a loss record under the original hull ID. A later manifest cannot restore those ships. An empty formation remains in the checkpoint and disappears from traffic. The 13 authored Hegemony hulks are separate catalog wrecks. Salvage, towing, removal and player-facing replication still need implementation.

## Mining

The authored field ID and rock index identify a rock. When changing a region label, update the field lookup key along with the region. Preserve the ID, seed, layout version and ordered rock array. Missing depletion means full mass. A later UTC day starts fresh, including after downtime. A timeline with a paused clock does not advance mining days.

The initial balance uses 10% of field capacity per day in whole-rock equivalents, with a one-rock minimum. Reaching that threshold adds one stress level per day. Four levels reduce grade by one step, seven by two. Each fully quiet day removes one level. The original profile is seed-based with nominal 10% rare, 30% uncommon and 60% common. This is provisional game balance.

beltStatus contains grade by index and sparse radiusScale values equal to the cube root of remaining mass. Zero means absent. The server records the extraction grade before charging the threshold. Only fields with catalog minerals and an identified actor generate a redeemable raw-mass claim. A regional worker attests acceptedMass, mineral and a unique cargoReceipt using redeem_ore. An exact retry returns the original receipt. The ledger does not credit a wallet or assume raw mass equals saleable tonnes. Final cargo integration, world rendering and a live Unreal handoff remain separate acceptance tests.

## Offline checks

Use tests/formation_ids.py with Content/GameData, tests/persistence.py and tests/universe_tests.py with the service binary, data directory and disposable wire fixture, plus the PersistentSimulation CMake target. The latter advances synthetic times without changing the machine clock. The WSL benchmark measures building and serializing sequential views in a local process. It is not a concurrent player capacity estimate.
