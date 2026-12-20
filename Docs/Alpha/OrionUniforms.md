# Orion uniform brief

Use the Terellian Alliance five-star emblem on Alliance uniforms. Keep the round patch circular and upright. Use the existing SSW rank and squadron artwork. The EarthForce Campaign Book, printed pages 105 and 106, is a reference for how to distinguish duty roles. All marks and garment patterns belong to the Orion design.

## Duty assignment

| Duty | Garment | Fit requirements |
| --- | --- | --- |
| Bridge command watch | Structured blue-gray command jacket, fitted collar and contrasting shoulder panels | Only while assigned to bridge duty. Check seated command consoles and overhead reach. |
| Ship staff and crew | Blue utility uniform | Keep elbows and knees clear during seated mess and workstation animations. |
| GROPOS | Olive green work uniform | Preserve clearance for equipment and crouching. |
| Flight crew | Dedicated one-piece pilot flight suit | Use articulated knees, gusseted shoulders, accessible thigh pockets, helmet neck seal, gloves, boots and a separate low-profile harness. Check ladder, cockpit restraint and egress poses. |

Issue the fitted faction flight suit by default. Preserve explicit armor choices after issue. Alliance and Marakan pilots also receive command dress. A Bridge posting equips it automatically and restores the underlying outfit when the watch ends. Command department membership alone does not qualify. Retain the separate flight-deck role colors for marshallers.

## Insignia and fitting

- Mount the [Alliance patch](../../ArtSource/SquadronIcons/Terellian-Alliance-Patch.png) on the left upper arm using the existing TerellianPatchAnchor and /Game/OrionWardrobe/Insignia/M_Terellian_Alliance_Patch.
- Line up the squadron patch and fabric name tape on the flight suit chest.
- On bridge duty, use a separate engraved chest plate and a matched pair of skinned shoulder pins. Read the grade and abbreviation from the same faction. Alliance plates use gold and Marakan plates use black with double tips. The fifth Marakan grade, Void Prefect, has four chevrons below a gold diamond.
- Run RigUniforms.py for Pilot and Zuri, then ImportUniforms.py in Unreal. Check the rank meshes and plates with VerifyUniforms.py. The metal is modeled and the engraving is a one-time text render on the plate material.
- Test shoulder deformation, helmet clearance and cockpit seating on the actual pilot bodies. Keep crew garments skinned for background NPCs.
