# Orion ladders

## Fighter boarding

The carrier stages boarding for the assigned aircraft at a ready launch slot. The pilot can walk into the approach or press E nearby. A successful climb hands control back to the existing carrier boarding sequence. Zodiac keeps its rear ramp and swivel seat. Falcon keeps its built-in ladder, platform and canopy.

Other AFighterActor airframes use a temporary ladder. With no sockets the fit estimates the deck from the nose gear contact point and derives a port approach from FighterCockpitRoot. Check the result against each hull before release, especially wide airframes and fixed canopies. The ladder does not animate a closed canopy mesh.

To tune a hull, author three sockets on its static mesh.

- LadderFoot sits on the bottom rung plane. Local X points from the pilot into the ladder. Keep local Z up.
- LadderTop is the upper foot placement. The temporary mesh rises 6.5 units per 0.9 units forward. Leave room for the step from the upper rung to this point.
- PilotSeat is the final pilot position.

Check the gear fully extended, the view from the deck, and clearance at the lip and canopy. Confirm that the portable ladder disappears before taxi. Keep the cross-aisle clear.

## Maintenance shafts

Place an SSWMaintenanceLadder actor at the lower rung facing into the shaft, with unit actor scale and yaw only. Set UpperLanding in local centimetres to the upper floor beyond the lip. Link Hatch to the personnel door controlling that opening. Use a separate ladder per floor. Provide the physical opening, walkable landings, guardrails and any required door controls in the deck geometry.

Open the authorized hatch, then press E at either end. The route checks room readiness and access at both ends of the action. The full capsule needs clear space along the shaft and across the top. A closed, unassigned or obstructed hatch must not transport the player. Never use this for a sealed room or an EVA outer door.

## Animation integration and validation

The automatic interaction uses Traversal Climb set 1 from the importer. Tools/Art/ImportOrionLadder.py creates twelve sequences under /Game/OrionWardrobe/Animation/Ladder for the mannequin and MetaHuman pilot. Each direction has separate enter, loop and exit takes. The character samples the donor root curves for vertical travel and the step across the lip. The number of loops depends on the rise. Fighter boarding ends with a seat transfer. Shaft traversal rechecks the hatch before moving the capsule. Idle, slide and individual step clips remain in the importer.

Run SSW.Orion.Ladder.Route for the route checks and SSW.Orion.Ladder.Kit for the sequence timing and curve endpoints. Then check approach from both sides, interrupted actions, locked access, an occupied exit, up and down traversal, camera clearance, and the carrier launch handoff in a rendered client when cleared for testing.
