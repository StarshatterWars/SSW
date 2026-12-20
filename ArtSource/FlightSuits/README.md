# Orion and Manticore flight suits

Open the four *_Flight.zprj files in Marvelous Designer for the simulated Alliance and Marakan outfits. The *_View.png images show the fitted garments. The plain *_Flight.png images are the 3072 × 3072 fabric maps.

Each garment uses 11 body panels plus four curved collar panels. The pressure bindings use shaped wrist and ankle rims with contrasting bands. The logos, harnesses, reinforced knees, belt and braid are surface artwork. The fitting forms have a temporary neck extension because the body export ends at the shoulders. Test the actual MetaHuman head and helmet, gloves, boots, seated pose and ladder reach before rigging for Unreal.

To regenerate, run FlightImport.py with NumPy, OpenCV and Shapely after the neutral shell step below. This builds the OBJ, MTL, fabric map and local fitting forms. FitGarments.py runs in the Marvelous Designer Python Editor from a blank project and checks the output names before starting. Select only missing jobs in that script. It uses a separate drape per garment and refuses to overwrite existing projects.

## Original Blender studies

These are original static garment prototypes for fitting and design review. Each Blender file includes its left sleeve insignia. Pilot uses the default MH_OrionPilot reference pose. Zuri uses MH_OrionPilot_Zuri. The body geometry is separate from the garments.

- Alliance uses blue-gray aramid, cobalt shoulder panels and the Terellian Alliance patch.
- Marakan uses charcoal aramid, red shoulder panels, high-visibility orange trim and the Marakan emblem.
- The assembled reference shell has separate overlapping panels, webbing, compression bands, collar and hardware. The collar, wrist and ankle openings are intentional. Helmets, gloves and boots are separate future equipment.
- Sleeve and leg lengths follow the exported joint positions. The garment cross sections and ease are preliminary. Validate against the whole body before production.

## Marvelous Designer fitting

Both factions use the same underlying fabric cut per body. The detailed insignia, webbing and pressure hardware remain in the faction Blender studies.

1. Use File → Import → OBJ for Saved/OrionQA/FlightSuits/Pilot_Avatar_mm.obj and choose Load as Avatar.
2. Use File → Import (Add) → OBJ for ArtSource/FlightSuits/Pilot_Shell_mm.obj. Choose Load as Garment and enable Trace 2D Patterns from UV Map.
3. Both files use millimetres, Y up and +Z forward. Keep the original axes and origin. Leave Align Bottom to Ground off so the cuffs stay above the floor.
4. Expect 11 panels comprising two front pieces, one back, four sleeve panels and four leg panels. Check the seams, particularly the armholes and crotch, before simulation.
5. Repeat with the Zuri pair in a fresh project. Check seated hip ease, shoulder reach, ladder knee flexion and neck seal clearance before adding equipment.

Run Blender 4.1 in background mode from the repository root with --python-exit-code 1 -P ArtSource/FlightSuits/DraftShells.py to rebuild both shells and matching local avatars. This requires the local MH_OrionPilot_cm.obj and MH_OrionPilot_Zuri_cm.obj references in Saved/OrionQA/FlightSuits. The old cm guide meshes are for visual reference only.

Static checks cover the starting pose. Cloth simulation, animation, texture fitting, weights and LODs still need validation.

## Pilot fitting pass

Pilot_Fitting.zprj contains the neutral fabric and body in Marvelous Designer 2026.2. The first drape hung too low. The current fitting uses 92% simulation shrinkage on both axes for the legs. The seven upper pieces use 79% across and 88% along the main cut, with the axes swapped for rotated pieces. These are fitting adjustments in the project, not baked into the OBJ files. The static avatar ends at the shoulders. Check the neck seal on a complete character before finishing the collar.

DraftShells.py balances the seam edges on both sizes before export. The neutral Pilot project is preserved for comparison.
