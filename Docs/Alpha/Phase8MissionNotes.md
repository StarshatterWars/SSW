# Phase 8 mission and simulation notes

These are SSW rules and tuning choices. See [research and limitations](Phase8ComparativeREA.md) for the separate evidence review.

## Mission authoring

Existing event indices are stable. Detect accepts an unexpired observation, including a bearing. Confirmed Fix additionally requires a zero-error sample no older than one second. Set TriggerShip to the observer and TriggerTarget to the observed ship.

Facing Down watches TriggerShip. Supply one TriggerParam with TriggerNParams set to 1. Values 1 through 6 select bow, stern, port, starboard, dorsal and ventral. The event must first observe at least 5% on that facing and fires once at zero. System Disabled takes a one-based system ID and watches a nominal or degraded subsystem become critical or destroyed. Omitting a selector skips these events. They sample while pending, after any event time gate. Keep the usual Damage event for hull loss.

The optional element doctrine applies to one flight. In Open Passage the two Razor flights demonstrate independent settings. Pickets use the following profile. Raiders inherit existing difficulty settings.

```json
"doctrine": {
  "detectionMs": 1800,
  "targetingMs": 1200,
  "evasionMs": 1500,
  "fighterReleasePercent": 85,
  "capitalReleasePercent": 90
}
```

* Negative settings inherit previous behavior. The fighter AI uses detection delay for ship threats, evasion delay for missile response, and targeting delay for secondary selection. Explicit detection and targeting times add for candidate evaluation from initial acquisition. Refreshing the same observation does not start a second timer.
* The release percentages restrict AI guided secondaries against ships. Zero holds fire. Above 100 is capped at weapon design range. The existing precision, patrol, fire control and salvo checks still apply. Point defense retains its separate path.
* InitialEMCON accepts 1–3. Zero leaves the ship setting alone. Ship ammo slots 1–16 and four reactor entries support sparse overrides. Negative entries inherit, zero explicitly empties. Persistent fleet condition still applies after mission initialization.

* CargoItem and CargoTonnes may request an existing freight option in tonnes for an offline AI scenario ship. Item limits and hull capacity apply. Passenger loads, players, fleet-bound ships, network sessions and Free Flight are excluded. Avoid combining the override with a required military cargo objective.
* Set LogTemp to VeryVerbose to inspect [Salvo] decisions for ship check fire, tactical control, sensor fixes, mission release limits and saturation.

## Fleet operations and contracts

An acknowledgement needs a new revision and the expected action or formation. Attack, escort and cover also require the intended object. Order cover still issues a command. Request support sends an advisory to connected fighters in the commanded group in the current region. It requires a fresh hostile fix, keeps up to four distinct requests per flight and expires each after 15 seconds of simulation time. It influences eligible AI scoring without writing targets into sensor tracks.

Free-flight combat contracts persist destroyed raider slots and loss of protected ships. A missing participant leaves the contract unresolved. After a five-second simulation grace period the encounter can recreate missing survivors in its original system and sector while the pilot is airborne. The contract deadline still applies. Old saves without loss evidence can require fighting a missing raider again.

Convoy Screen is a repeatable Security job. Protect three transports for 180 airborne seconds in the issuing region. Each survivor earns one third of the base reward, rounded down after summing shares. All three destroyed fails the mission. The normal receipt and journal handle settlement.

## Regional simulation

A live missile with a ship assignment keeps the relevant region on the collision step and prevents local traffic abstraction of the targeted ship. This includes launch delay. Losing the assignment removes this exception. Universe service outcomes remain authoritative.

Terrain foliage already uses a stable body-space climate table. The visible weather family can stay in the neighboring biome inside the 45–55% overlap to avoid rapid switching. Explicit areas and indoor suppression take precedence. Lift motion uses the existing ship-relative support frame.

Offline patrols may coast on their stored velocity for up to five seconds and five kilometres on a same-sector wake. The cache holds 256 local journey timestamps and is discarded at session boundaries. Obstacles along the segment veto prediction. Normal safe-spawn checks still apply. Cargo, support flights and service-owned journeys do not receive patrol prediction. The PatrolWake test measures the position calculation against 128 fixed obstacles, excluding actor creation, rendering and full simulation cost.

A repeated active order without a new revision is shown as already active. It does not earn a second acknowledgement or completion record.
