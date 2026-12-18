# Carrier frames and planet streaming

18 December 2026. Read-only PTU 5.0.204.47090, change 13416434. The executable matches the [PE inventory](OrionDeckComparison.md). REA identified the binary. A separate local reader scanned printable strings in the PE .rdata section and parsed 1,429,625 ZIP64 central directory names in Data.p4k. No game was started. No game code, geometry or archive payload was imported. Offsets below are hexadecimal file offsets. Names can include unused editor features. They establish vocabulary, not runtime ordering or performance.

## Local grids

| Observation | Where to verify |
|---|---|
| Parameter names for base, sphere, box, voxel, CGF, visibility area and component grids | 90ee9e8 through 90eed90 |
| Child parts and manual transition labels | 911e958 and 9465a40 |
| Local grid primitive, field, bit voxel, portal and containment labels | 99f67c8 through 99f6860 |
| Local grid creation and destruction on a physical proxy | 9a42a40 and 9a42b18 |
| 98 archive paths containing physics followed by zero or one separator and grid, case insensitive | 76 CGF, 11 CGFM, 7 CGA, 4 VVG. Examples include the 890 Jump, Fortune, Syulen elevator and deluxe hangar lifts. Counts are files, not active physics worlds. |

## Smallest useful UE test

Preserve the authoritative ship simulation. OrionDeckMotion.h already measures displacement in the supporting component's frame. OrionMoverComponent.cpp also updates the based contact when a belt moves. OrionTowComponent.cpp measures rolling distance in carrier space. A second transform on top of these would risk double motion.

1. Prototype one carrier frame and one child lift. Use a stable frame identifier independent of the floor tile or streamed actor. Keep Chaos collision in the existing world. Use an explicit doorway volume and a short overlap zone for transfer. Do not transfer on every floor component change.
2. At the same simulation timestamp, transform local position to world via the old frame, then into the destination. For velocity, add the old frame's linear velocity and angular velocity crossed with the offset from its origin, then subtract those terms for the new frame and rotate the result into its axes. Use radians per second and rigid frames without art scale. Let Mover own passenger movement. Apply the conversion once on authority change.
3. Test standing, crossing both ways, reversing a lift, jumping and losing the base on a rolling carrier. Compare deck-relative slip and 95th percentile frame time to the current implementation. For network tests include the frame and its revision in the same update as the local pose. Reject stale transfers. Keep lift and threshold collision available for an unseen passenger.
4. For performance, index equipment by deck and compartment. Refresh membership on door or lift events. Only deactivate unoccupied props outside occupied and adjacent cells. A coordinate change alone saves no render work.

## Genesis and terrain

CIG describes Genesis as a suite in [Brave New Worlds](https://www.youtube.com/watch?v=wYvPpQ25XGc). The 24 archive matches for Genesis occur under Objects, Animations or UI and include Starliner content. They are not evidence of a standalone terrain package. The PTU contains more specific BiomeBuilder labels.

| Observation | Offset |
|---|---|
| Planet biome cache creation | 90b4cd0 |
| Invalidation of overlapping scattered objects | 90b4678 |
| Scattering, slope and decals | 90b4f38, 90b5400, 90b5608 |
| Spawn cell cleanup and initialization | 90b5868 and 90b6b18 |
| Physics pre-spawn for bubble positions | 90b5f28 |

The connection between these particular labels and the public Genesis presentation is an inference. No cache size, spawn distance, procedural algorithm or server policy was recovered.

For SSW, use HyperPlanetClimate.cpp's biome weights, slope and elevation as inputs for deterministic ground cells. Key each cell by system, body, integer surface coordinates and generation revision. Keep changing weather and lighting outside the static placement seed. Exclude runways and authored bases before placement. Build candidate transforms on workers from immutable snapshots. Install grouped instances on the game thread with a frame budget. Warm collision along the predicted landing path first, then decorative instances. Evict after leaving a wider radius and discard stale worker results. Verify identical placement on return, no runway collisions, bounded memory during repeated flyovers and no change to space-only missions.

## First implementation, December 18

Orion measures foot displacement relative to the tagged ship frame or elevator cab. A support change on the same ship reprojects the previous contact at the current transform. Mover retains ownership of capsule movement and collision.

The shared per-body climate table feeds WorldScape temperature and humidity before authored overrides. Hyper's local weather uses the live surface channels on Janek. [Planetary weather](PlanetaryWeather.md) supplies the active region state, with clear and scripted overrides. A bounded predicted position requests collision ahead of the observer while retaining current coverage. The spherical sector cache and instancing belong to WorldScape.

Hyper's basic forest PCG graph supplies five mesh selectors. Run Script/StageHyperTerrain.py to stage the donor packages through the importer, then Script/BakeHyperForest.py as an SSW Unreal Python commandlet to regenerate the C++ selector list. The SSW sampler replaces the planar Landscape sampler. Sector sizes and candidate limits are SSW settings. New Fab assets always enter the importer project first. Verify their materials, size and package dependencies there before migrating them to SSW.

Janek's vegetation mask and late-instance check extend 150 m beyond the 12 km half-width grading area. Other focused bodies protect a 1.5 km radius around known site directions. These distances are design choices. Verify them during flyovers, especially near large installations.

Remaining validation includes memory growth on repeated approaches, actual frame times, door-to-lift travel in a live session and matching the advanced graph's original Megascans references.

## Planet sectors and settlement sites

The public [Brave New Worlds presentation](https://www.youtube.com/watch?v=wYvPpQ25XGc) inspired the use of layered environmental rules. The following distances, thresholds and formulas are SSW design choices.

SSW samples a planet-fixed 3D grid on the reference sphere. The climate catalog limits which habitats can contribute. Moisture varies over 4,096 m cells. Adjacent cells blend smoothly, including across the poles. Smaller 176 m and 83 m fields select exposed rock, damp hollows, tree cover and clearings. The per-species density test runs after WorldScape's existing eligibility filters. Hyper's graph supplies the mesh list. The small WorldScape streaming sectors remain independent of habitat size.

Mission sites retain their original radial positions. Population sets the district search radius, capped at eight rings. A city of 13.1 million can use 49 sites on a 4,096 m grid. The port stays at the centre. Terrain and the local mixture of meadow and woodland select additional districts. A populated city can also support a satellite town with up to nine full-size City00 districts, spaced 1,000 m apart. Only accepted districts enter the foliage exclusion grid.

The scene builder samples the centre, four corners and four edge midpoints. It requires 3 m of water clearance and tests grade and departure from a fitted foundation plane. The Janek runway has an additional perimeter check. Visual districts do not add collision, economy population or AI simulation. The surface pass keeps authored sites even where the original coordinates are underwater. Janek Port has a dedicated island because the unmodified terrain lies 3.57 km below mission sea level. The full and height-only samplers share its 26–40 m shelf, with the coast starting 23.5–32.5 km from the centre. No other site receives that override. In the Janek editor preview, the port sits 29.25 m above sea level and contains 30 city districts with 8 satellite town districts. This is a placement check. It does not validate the rendered skyline or live frame times.

## UE 5.8 sector scheduling and noise reuse

The source catalog is Content/GameData/Galaxy/planet_biomes.json. The climate loader reads the shared catalog once per process. Restart the editor or client after editing the file. City locations and population stay in galaxy.json.

WSFoliageWindow.h gives the active surface region a six-face address in body space. For Janek, level 11 has 2,048 cells per face edge. Janek Port is +Y (326, 1511) and the station is +Z (985, 1001). Addresses do not allocate a planet-sized array or replace the continuous climate lookup. Native scatter layers still use their own spacing, so crossing a small grass cell need not restart an entire forest. Empty results count as completed work. A layer refreshes on cell movement, re-entry into its altitude band or explicit regeneration. Use ForceRegenerateFoliage when changing masks outside the normal terrain refresh path.

The first four RockyWorlds terrain LODs can reuse exact samples before live volumes and climate are applied. Use ws.ReuseTerrain 0 for a control run. The slot arrays are bounded by 2 MiB per cached LOD on this Win64 build. Collision meshes still use their own samples. Timing comparisons in Starshatter.Terrain.JanekGradeWaterClearance cover three warmed terrain noise passes with a 6 m step, not total frame time. Starshatter.Terrain.FoliageWindow checks dispatch counts. Starshatter.Terrain.HabitatSlopeBound checks conservative slope rejection against the full species calculation.

## Hyper biome mapping

The Hyper 5.0 donor in D:/Hyper-GameDev-Suite contains Content/Hyper/Core/WeatherManager/Datamodel/Enumerations/E_Biomes.uasset (SHA-256 33871F343AC090E37DD29F200B4B2F695BCF26D1F1DAA732BB855D822AF29DCA). Its five display names match Aquatic, Grassland, Forest, Desert and Tundra. HyperBiomes.h resolves those names once per catalog entry. C++ controls the local placement and weather rules independently of Blueprint enum ordinals.

| SSW label | Treatment |
| --- | --- |
| Aquatic, Grassland, Forest, Desert, Tundra | Direct Hyper families |
| Wetland | SSW marsh sub-biome combining Grassland and Aquatic traits. It does not create open water or authorize an entire dry meadow. |
| Alpine | Tundra family with SSW's existing elevation and temperature profile |
| Barren | Dry mineral terrain without Hyper vegetation or surface precipitation |
| GasGiant | No terrain table |

The JSON remains the authority for allowed labels. Weather uses the active family. Ocean geometry remains under the planet's WorldScape profile. The test Starshatter.Terrain.HyperBiomeCatalog checks every body against the loader and rejects unknown names.

## Spawn ownership follow-up, 18 December 2026

REA PE resource record ev_e79f8aa5ab804244d164eb4605f20450982879f57aa93427af9220dc3d0c42db matches the binary digest in [Planetary weather](PlanetaryWeather.md). A separate local scan found x64 RIP-relative LEA candidates in .text resolving into the BiomeBuilder string range. Values below are hexadecimal .pdata range starts (RVAs), not verified function boundaries. A range may be a compiler fragment.

| Range | Referenced labels or diagnostics |
|---|---|
| 2c309a4 and 2c30a82 | Mixed cell authority and duplicate spawning warning |
| 2d0c720 | Physics entity pool size, waiting on the pool and deletion debugging |
| 2d15cfe | Overlap invalidation and planet cache lock |
| 2dac990 | Preparing physics for bubble positions |
| 2d6d4a0 and 2c920a0 | Physics job completion and queued physical entity deletion respectively |

The evidence supports investigating separate ownership, physics preparation and cleanup. It does not establish runtime behavior, a specific partition shape, a cache size or a Genesis release version. No process was started.

WorldScapeRoot_Grid.cpp already checks instance seeds during pending work and has dedicated-server asset filters. Those checks alone do not establish a single owner across network peers. For an SSW landing test, approach the same base with two pilots, overlap their streaming cells, unload one pilot and reconnect. Count unique server IDs for interactive objects, verify client foliage cannot add a second blocker and check that a late job cannot repopulate an invalidated runway. Measure collision readiness separately from visible foliage.
