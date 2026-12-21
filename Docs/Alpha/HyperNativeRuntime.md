# Hyper 5.0 in SSW

SSW implements the game rules it uses in native code. Keep animation clips, mesh data, authored materials, Niagara effects and other presentation assets in Unreal. Import donor content through the importer project.

| Function | Implementation to inspect |
| --- | --- |
| Ground movement, traversal, view and pose | Hyper/HyperOrionMovement.cpp, OrionMoverComponent.cpp, OrionTraversal.cpp, OrionFirstPerson.cpp, OrionLocomotionAnimInstance.cpp and OrionPilotRetargetAnimInstance.cpp |
| Health, damage and condition display | Hyper/HyperHealthComponent.cpp, HyperDamageComponent.cpp, OrionCharacterVitals.cpp and OrionConditionOverlay.cpp |
| Keypad and loadout | Actors/OrionKeypadLockComponent.cpp, Hyper/OrionCarryEquipment.cpp and Display/OrionEquipmentPanel.cpp for issued equipment |
| Climate and surface presentation | Hyper/HyperClimateData.h, HyperBiomes.h, HyperPlanetClimate.cpp, HyperSurfaceWeather.h, Hyper/WeatherController.cpp and Actors/NativeTerrainActor.cpp |
| Forest selection and placement | Script/BakeHyperForest.py extracts graph settings for HyperForestLayers.inl. WorldScape evaluates placement in C++. |
| PSO precaching | Plugins/HyperPSOCache/Source |

## Data contract

Content/GameData/Galaxy/planet_biomes.json lists allowed biome names per body. EHyperBiome uses independent flags. FHyperBiomeDefinition supplies the SSW climate centres, traits and tint. Wetland, Alpine and Barren have distinct IDs. A wetland can share surface traits with Aquatic and Grassland without enabling either as a separate biome. GasGiant has no surface. The loader caches pointers to immutable definitions for sampling.

Run Script/BakeHyperWeather.py with the importer Python commandlet to rebuild Content/GameData/Galaxy/hyper_weather.json from DT_AquaticTransitions, DT_DesertTransitions, DT_ForestTransitions and DT_TundraTransitions. Commit the output with any schema change. SSW stages GameData as UFS.

FHyperWeatherTransition::Catalog reads the table once on first game-thread access. UHyperClimateLibrary::GetWeatherTransitions filters by exact biome, source state and season. The optional Spring fallback is enabled by default for seasons missing a matching row. Disable it to query only original tags. A row can contain repeated season labels and is returned once. No Grassland table was present. The exported seasons are all Spring. Clear rows sum to 1.1 for Aquatic and 1.4 for Desert. Preserve the individual values. Treating these as a normalized distribution would change their meaning. The existing mission simulation still selects the weather. The query exposes the original data to native and Blueprint callers without overriding mission outcomes.

## Ground weather areas

The native world subsystem `UWeatherController` follows the global biome, section and control-area structure in Proxima III. Hyper's cloud material runs on the existing volumetric component during ground missions. The terrain actor restores the previous cloud material and scattering when leaving the surface. Run `Script/StageHyperWeather.py` to stage the presentation assets through the importer.

Register a site once with its scene component, the number of local units in one metre and its weather areas. A site follows its component through origin changes. Areas use metre offsets from that frame. A positive radius selects a sphere. A closed spline can supply an XY outline relative to its centre and a vertical half-height. Otherwise use box half-extents. Biome sections and temperature controls select the highest priority independently. Any overlapping shelter blocks weather. Without a section the terrain supplies the biome.

Janek registers one sheltered volume per 4 m roof module, from the apron up to the roof. Include the same registration when adding another base or constructing rooms procedurally. A roof mesh alone does not register a volume. The pilot samples local conditions for gameplay. The view controls precipitation, rain audio, lens and fog visibility. Crossing indoors stops those effects immediately and leaves the exterior forecast running.

SSW uses the shared forecast for strong fronts and scripted weather. High and moderate cloud states on dynamically forecast sites can vary by biome according to the donor table in stable 15-minute simulation intervals. This interval is an SSW choice. Hail uses the precipitation fallback. Test `Starshatter.Terrain.HyperAreas` and the launcher Janek control-room entrance and exit after layout changes.

## Orbital seasons

The command display uses Terellian Normal, an Earth Gregorian date derived from the universe clock via FDateTime. Its default epoch is 2228-01-01. Campaign elapsed days are 86,400 seconds. Local orbital years never change those dates or mission timers.

Content/GameData/Galaxy/galaxy.json stores yearSeconds for every planet in the main catalog. It is a derived value, 2 pi times the square root of a cubed divided by G times the combined mass. GalaxyJsonCatalog regenerates it on save and validates it if present. Old data without the field remains readable. Moons inherit their parent year and store lunarPeriodSeconds for motion around the planet. The rot field is sidereal hours. Missing rotations for 16 moons were set to the two-body period. A matching retrograde orbit reverses the spin. The solar clock projects the direction to the star into the equatorial plane before comparing it with the local meridian. A fixed base position still has a moving meridian. BodyRotation.h supplies the clock and prediction rules.

Run python Script/ListOrbitalDays.py to verify periods and regenerate [the day and year register](OrbitalDays.md). Its density checks are screening flags. They do not establish long-term orbital stability.

58 semi-major axes were clipped to 2147483647 metres. The corresponding individual system JSON orbits were restored by name. Tarsus and Theramin match Tarsus I and II by mass and radius. The additional Black, Museum and Tarsus source files keep their local names. This change does not register extra systems or rename existing ones.

At a surface climate refresh, use the simulation period computed from the semi-major axis and combined masses. SampleOrbit solves Kepler's equation with the same bounded eccentricity as the flight simulation. Project into the orbital plane and use true anomaly measured along the path, so an eccentric orbit spends unequal time in the four seasonal quadrants. A moon uses its parent planet's stellar year and its own tilt. A missing orbit gives a neutral declination and Default season.

The data has no equinox epoch. SSW takes periapsis as the northern spring crossing for a positive tilt and reverses the phase for negative tilt. Seasons are centred on equinoxes and solstices. Southern sites are offset by half an orbit. A zero tilt produces no seasonal solar elevation or temperature term. The annual angle determines solar declination for the local sun vector. The temperature response remains a game approximation. Neither the time of year nor mission storms reroll terrain.

## Rechecking

Run Script/AuditHyperRuntime.py with the SSW Python commandlet. Inspect Saved/HyperAudit.json for package types, PCG graph references and same-name candidates. The detector checks the Hyper mount, the Orion gait directory and matching Blueprint names against the local donor. Modified assets renamed and moved elsewhere may escape this check. A name match alone cannot establish provenance.

Run Starshatter.Terrain.KeplerSeasons, Starshatter.Terrain.HyperBiomeCatalog and Starshatter.Terrain.HyperWeatherData after changing authoring data.
