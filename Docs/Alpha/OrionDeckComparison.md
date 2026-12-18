# Orion deck motion and simulation comparison

18 December 2026. Read-only local Windows inspection. None of the four games was launched. The REA PE import reader identified the images below. A separate scan located printable ASCII strings of 5 to 125 characters at the listed hexadecimal file offsets. The two methods agreed on all five SHA-256 hashes. Import counts refer to standard DLL descriptors. Labels can survive from tools, tests or disabled features. They do not establish execution, update rates or authority over a multiplayer world.

## What the clients contain

| Image | Direct observations | What to test in SSW |
|---|---|---|
| Earth & Beyond release client | LIGHTMAP_CHUNK at 77191c, Land::Update_Lightmap_ManualThreaded at 7719a8, Camera_Dock at 782e18, VendorInventory at 78fe4c and COMMOD_EXCHANGE_VENDOR at 7804f8. The interpolator test at 77542c gives no timing or network guarantees. | Profile lighting work separately from docking cameras. Compare opening a vendor with one local stock page against loading a complete transaction history. The lightmap strings concern terrain and cannot establish baked ship lighting. |
| Nexus DX9 | Imports d3d9.dll. Occlusion query text at 3350f4, addDockPoint at 33adfc, numDockPoints at 33ae1c, getDockPoint at 33ae3c and dockOut at 33ae4c. No useful economy hit in this search. | Check every lane with an explicit attachment point and release event. Measure occlusion query cost before adding more queries. These labels give no tug physics or crew scheduling algorithm. |
| EVE Trinity DX12 and Destiny | Trinity imports d3d12.dll and dxgi.dll. GenerateLightmap at 13327e8, Hangar Video planeset at 13a1468. Destiny has a zero-timespan interpolation diagnostic at a3418 and extended-warp interpolation diagnostic at a69e0. Both import blue.dll and python27.dll. | Disable updates on unseen media surfaces. Test duplicate timestamps and long gaps on a moving carrier. Consult [previous EVE economy findings](Phase-F-Economy-REA.md) for market evidence. No history horizon can be inferred from these two libraries. |
| Star Citizen PTU | DockingAnimator at 8abb8c8, PhysicsGridPart at 8af9df0, hasPhysicsGrid at 8afa8e8, visarea_viewdistratio at 8b1c8f0, ClientPrediction at 91ec248 and a network time sync test label at 9be6868. | Separate deck-local motion from carrier travel and visibility. Exercise corrections during boarding. The names support the presence of grid concepts but do not reveal the grid hierarchy, server implementation, NPC cadence or a performance benefit. |

## Decision for Orion

Use existing deck simulation as the authority for a transfer. Sample the short approach and withdrawal transforms authored in Sequencer. Track signed tyre displacement in deck space so hull motion cancels. This is an SSW design choice. Nothing here establishes that any comparison title uses that specific method. For economics, crew and multiplayer, retain the current authority model pending instrumented SSW tests. No third-party measurements support a specific tick rate or record cap.

## REA evidence

- client.exe (32-bit, 17 DLLs)
  `ev_34afca6ec6e4632ab791ef129a5207027ccd80f1f0cbe8998fd09cd5a00fa637`
  SHA-256 `82663b2f99f639f4e49d43083b0e2bc0d7ed8b76a95eeb22dd9cc9d6079f7562`
- nexus_DX9.exe (32-bit, 15 DLLs)
  `ev_59a14ef73978244659cab15c8461e67e4b262a96370b95b112d1d590f8926356`
  SHA-256 `02dff4b7a9f32c03734dcfad4432e67a5ba06f7f55ff7f015abef4dd10566497`
- _trinity_dx12.dll (64-bit, 27 DLLs)
  `ev_95880400e55155b45494de10e380ed013d379ccad6cb98fdb40fc2db68114a46`
  SHA-256 `48cca94bd8551938ca6bc80c73d72a0874838d27b480170c8caf7be81e46851f`
- StarCitizen.exe (64-bit, 53 DLLs)
  `ev_84eba3ac91ef43e714454bd7b54b6be717e51c4944e71970bfe2fef5f7b52299`
  SHA-256 `7698554922fab31f4f2d3d213831e72e0acb0389c57f2ab88c2f9b491953ef8b`
- _destiny.dll (64-bit, 12 DLLs)
  `ev_268f0be742ea83ed4a133efeb9e6735fbc8f673a85a20191fe5320ddcb5194e0`
  SHA-256 `c87c15af959d6568f8599cc0b730a69bfbbc613ee5dd0f3ed83d4ce2e261576f`
