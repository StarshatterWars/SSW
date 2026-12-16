# Orion local movement review, 16 December 2026

## Static evidence

The read-only PTU executable had SHA-256 7698554922fab31f4f2d3d213831e72e0acb0389c57f2ab88c2f9b491953ef8b. REA timed out during whole-program analysis. Targeted local Ghidra decompilation produced six approximate listings. No client was started for this analysis.

| Local diagnostic reference | Virtual address |
| --- | --- |
| CPhysicalEntity::CreateLocalGrid | 0x147111bd0 |
| CPhysicalEntity::IsPointOutsideLocalGrid | 0x14712cc70 |
| SLocalGrid::PointInside | 0x146d8ddc1 |
| SLocalGrid::UpdatePrimitives | 0x146da7b40 |
| SLocalGrid::UpdateBitVoxels | 0x146da6100 |
| SLocalGrid::UpdatePortals | 0x146da7320 |

The outside test conditionally queries a grid and separately compares three coordinates against bounds. Other names above come from string references and may identify part of a routine. Transition portal and manual transition diagnostics also exist. This does not establish the runtime scheduling, network prediction, cell sizes or performance of those systems.

## SSW implementation and validation

Orion indexes travelator volumes in carrier coordinates. A rider queries one cell, then checks the actual belt volume. Mover advances the base contact by the swept displacement to prevent idle rider snapback. This index only covers travelators. No remote economy or NPC service changes.

Launcher Free Mode, copied 444-ship career, Janek, Deck 11, instrumented editor build 20261216-120624Z. Opposing lanes returned ±180 cm/s. Walk, run and sprint registered 155, 420 and 700 cm/s. All 95 sampled face and body head and neck positions agreed to the logged precision. Only one avatar was sampled in this run.

| 15 s stationary window | FPS | p95 ms | Frames within 16.67 ms |
| --- | ---: | ---: | ---: |
| Baseline | 29.21 | 55.19 | 0/436 |
| Visible interior Lumen contributors and capture cap | 32.44 | 55.75 | 0/486 |

These are provisional measurements with background analysis running. The comparison does not isolate the grid cost. Repeat without analysis and capture CPU and GPU traces before attributing the slow frames. Check for indirect lighting changes during fast turns. The capture cap applies across the renderer while the local interior view is active.

Final Win64 Development Editor 20261216-121521Z passed 14 targeted automation tests after removing the live probe. The full in-game walkthrough preceded the final test helper extraction.
