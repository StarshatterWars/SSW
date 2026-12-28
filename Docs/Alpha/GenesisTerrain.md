# Planet surface streaming and airfield safety

## Evidence from the December 28 check

The local LIVE manifest reports 5.0.205.51942. REA identified x86-64 PE SHA-256
`fcc39be9a61f04b89b7ef1bc8928669686313173e11494d17c88868e762d9a21`.
Run `python Tools/Art/CheckGenesisEvidence.py <authorized-executable-path>`
to compare the fingerprint and 15 ASCII labels after updates. Offsets below
are file offsets in this build. Recheck the surrounding help text if the hash changes.
The check never launches or attaches to the game.

[Cloud Imperium's Alpha 5.0 release notes](https://robertsspaceindustries.com/en/comm-link/Patch-Notes/21486-Star-Citizen-Alpha-50)
describe stable geography, environmental placement rules, distant surface
shading and GPU generation. The static observations below establish the presence
of named controls and diagnostic text only. They do not establish the shipping
defaults, algorithm, data format, cell size or exact runtime scheduling.

| Local observation | SSW application |
| --- | --- |
| 0x8a14f40 and 0x8a15048 describe waiting for planetary and material inputs before generation. | Keep the last valid surface while preparing the next version. Reject stale work by planet and generation ID. |
| 0x8a150e0 to 0x8a151a8 describe a client movement threshold for biome checks. | Key foliage to its streaming cell. Recheck after crossing a boundary, changes to masks or a teleport. |
| 0x8a14c60 and 0x8a14db0 describe altitude-based physics suppression and retaining cells during concurrent requests. | Preserve the current contact surface while WorldScape prepares predicted contact patches. Keep critical runway collision independent of rendering. |
| 0x8534628, 0x8534840 and 0x8534978 name separate virtual texture page widths for height, packed surface and scatter. | Budget height and decorative work separately. A missing decorative page must never invalidate collision. |
| 0x8a2afa8 describes a per-tile ground ID cell limit. 0x8a2b0e0 and 0x941d710 concern persistent instance buffers and physics pooling. | Use instanced scenery and cap new work per update. Track pending and retired instances separately. |

## Local implementation and next checks

WorldScape already caches pre-volume rocky samples per near LOD. The fractional
noise cache fix preserves the exact input type. The Janek moving mesh check
recorded 42,394 hits in 49,146 samples. This is a CPU workload measurement.
Terrain changes, flight safety and rendering still need independent tests.

For a future persistent cache, key immutable pages by body, seed, face, cell,
LOD and terrain recipe revision. Keep runway grading analytic at the local
surveyed datum. Sample the same graded surface for collision and presentation.
Update moisture and weather independently. Test page seams, returning to a body,
arrival with an empty cache and a late worker result after region change. Measure
95th percentile frame time and peak residency before expanding the bake.

## Movement test in BuildEcoSystems

REA opened the executable. Its Ghidra analysis timed out during import. A
separate local PE and Capstone pass over the same SHA-256 identified the
following x64 relative virtual addresses. These are static observations.

- 0x2a7f537 and 0x2a7f577 associate the movement distance and enable flag
  with fields 0x128 and 0x12c. The same pair is used by the candidate below.
- 0x29b9648 and 0x29b966a reference BiomeBuilder_Management.cpp and
  CBiomeBuilder::BuildEcoSystems. The block at 0x29b9efa tests the enable
  flag. With the flag clear it branches around the distance gate.
- 0x29b9f50 checks a prior three-component sample. Two paths at 0x29b9ff8
  and 0x29ba0c4 subtract components in double precision, sum their squares
  and narrow to single precision. One path includes coordinate conversion.
  An initial sentinel of maximum finite float is present at 0x29b9fa3.
- 0x29ba126 converts the integer distance to double. The call at 0x29ba12e
  reaches the CRT pow import through 0x836364b with exponent 2.0 at
  0x84a50c8. 0x29ba137–0x29ba148 take the skip branch unless displacement
  squared is strictly greater. The accepted path conditionally stores a new
  position at 0x29ba181 and 0x29ba18a. Downstream labels include bubbles
  considered for spawning and initialization of new spawn areas.
- CWorldBuilder::UpdateBubblePositions calls CBiomeBuilder::UpdateBubblePositions
  at 0x2b1991b. The latter advances by 48 bytes per input at 0x2b19825.
  A branch copies a record, another replaces three components before append.
  The full record semantics and live threshold remain unverified.

The comparison is strong evidence of a client movement gate for one ecosystem
update path. It does not establish how the game generates heights or how often
it updates collision. SSW already skips unchanged foliage cells in
FWSFoliageWindow::Visit. Avoid a second blanket threshold that could delay
a required boundary crossing. Keep completed uploads and collision independent.
