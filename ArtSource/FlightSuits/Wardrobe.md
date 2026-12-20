# SSW flight and service uniforms

This is an asset library for the Pilot and Zuri bodies. Wardrobe.json lists Unreal object paths for 64 combinations. Each preset supplies the jumpsuit, its slot-zero override and boots. Flight and flight deck jobs also have gloves and a fitted pressure helmet. The command preset is marked bridge-only. Runtime assignment and enforcement are separate from this asset import.

Use the existing MetaHuman body as the leader pose. Hide covered skin and keep exposed hands for duty clothing. Fit the static pressure helmet through SetWornHelmetMesh using the corresponding face. The pressure shells have clear visor materials in Unreal. FittingPreview shows a dark studio visor on the empty shell. SM_Pilot_FlightHelmet and SM_Zuri_FlightHelmet are alternative fits of the old helmet.

## Reproduction

Use the SSW root as working directory. The Rig folder contains the simulated drapes, fitted Blender scenes and baked FBX files. To import the supplied maps and meshes use the Unreal Python commandlet with ImportUniforms.py followed by ImportHelmets.py, then VerifyUniforms.py in a fresh process. The scripts target /Game/OrionWardrobe/FlightSuits. Reimport replaces generated assets there. The source shared skeleton and existing gameplay animations are retained.

To regenerate the sources, use Blender 4.1 in background mode with three CPU threads. The scripts read the project's UE FBX exports in Saved/OrionQA. Supply MH_OrionPilot and MH_OrionPilot_Zuri body exports there, MH_OrionLadder clips in ClimbAudit, and the face, existing equipment and PilotFlipsSwitches exports in FlightSuits. Run RigUniforms, GearUV, FitOriginalHelmet, PressureHelmet, Cockpit and FlightLadder separately. Run Uniforms, Fabric and Catalog in Python with NumPy, OpenCV and Shapely. Fabric uses the installed Designer fabric_009 graph and CPU engine. The maps use sRGB albedo, DirectX normals and linear occlusion, roughness and metallic in RGB order. FinishBlends refreshes the fitting scenes. FittingPreview accepts arguments such as Pilot-Alliance-Flight or Zuri-Marakan-Flight.

## Verification on 2026-12-20

Unreal 5.8.4 commandlet reload passed with zero errors and warnings. The 12 meshes have 141832 vertices in the UE weight audit. Every vertex has normalized weights with up to eight influences. The largest reference translation difference was 0.000121 cm or less. The initial Blender FBX import triggered automatic bind-pose reconstruction.

CheckUniforms runs CPU geometry checks for four flight suits. Each suit was tested on 355 ladder frames and 121 seated frames. Ankle and hand positions were compared to the exported ladder animations. Maximum component drift stayed below 0.5 cm. No external suit intersections with the helmet, gloves or boot shells were found in the final checks. The checks exclude intentional overlap at sleeves and trouser ends. The face check uses the neutral head mesh. Hair, animated facial expressions, contact with the physical ladder and cockpit, and rendered gameplay have not been tested. The existing live character and cockpit bindings are unchanged.
