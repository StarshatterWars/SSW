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

### Rebuilding the ladder clips

1. Immediately after retargeting, run `Tools/Art/SampleOrionLadder.py` in Unreal Python. It requires the original vertical travel in each clip.
2. Run `python Tools/Art/FitOrionLadder.py` with NumPy. It rotates the elbow around the shoulder-to-hand line, checks hand placement and removes duplicate pelvis travel. The character already moves along the ladder using the donor curves.
3. Run `Tools/Art/ApplyOrionLadder.py` in Unreal Python to save the fitted tracks. Keep all intermediate JSON under `Saved/OrionQA` and regenerate it on every reimport.
4. Inspect the helmet at each loop boundary and the armor at maximum elbow flexion. Check both directions and the transition into the cockpit.

Run SSW.Orion.Ladder.Route for the route checks and SSW.Orion.Ladder.Kit for the sequence timing and curve endpoints. Then check approach from both sides, interrupted actions, locked access, an occupied exit, up and down traversal, camera clearance, and the carrier launch handoff in a rendered client when cleared for testing.

### Flight armor inspection

Run `Tools/Art/CheckOrionArmorWeights.py` in Unreal Python to check normalization, influence count and invalid weights on the armor source mesh. The helmet is a static mesh on the face component. Its alignment depends on updating the face after sampling the body.

For the December 19 boarding pass, the Unreal round trip retained 14,465 vertices with at most 12 influences each. The local weight transfer updated 269 vertices. At half-frame samples over the six MetaHuman clips, the largest increase in arm edge length fell from 4.22 cm to 4.02 cm. The number of edges stretching more than 3.2 cm fell from 16 to 12. These measures describe the inspected FBX deformation, not a guarantee about every rendered LOD.
