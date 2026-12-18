# Planetary weather

## Evidence and scope

The [CitizenCon 2954 Genesis presentation](https://www.youtube.com/watch?v=m3eHBhHsrm4) shows moving planetary weather and changes in local precipitation. A read-only Ghidra 12.2 inspection of the local PTU StarCitizen.exe (SHA-256 7698554922fab31f4f2d3d213831e72e0acb0389c57f2ab88c2f9b491953ef8b) found these string references. No game was launched.

| Label | Virtual address |
| --- | --- |
| WeatherMaps::GetWindMap | 148ada998 |
| PlanetWeatherQueries::PushWeatherMap | 149b1d97d |
| DayNightCoolingHumidityModifier | 1490b2228 |
| planetPrecipitation | 149097ec8 |
| CWorldBuilderWeather::UpdateWind | 1490cb8d0 |
| PvcDownsampleWeatherMap | 148c1f9b0 |
| Weather.windMapRotationSpeed | 1490b4168 |

These names establish vocabulary only. They do not establish an algorithm, map resolution, equations or network behaviour. All coefficients and the travelling-wave model are SSW design choices.

## SSW implementation

PlanetFront::Evaluate samples a spherical field at a body-fixed direction and stardate in seconds. Stable system and body names seed the same fronts across sites. Longitude wraps through a 3D rotation. Front speed is 9 to 17 metres per second with a five-day deformation cycle. The resulting strength, humidity and cloud cover select a local weather state. Dry profiles support dust storms. Wind is tangent to the sphere.

TerrainRegion samples at the active observer, caching for up to ten simulated seconds or until a horizontal displacement of 100 metres or vertical change of 50 metres. The region shares one weather state for flight visibility and sky. Explicit Clear sites remain clear. Empty and Scripted profiles and unknown bodies use legacy weather. Unanchored bases use catalog latitude at longitude zero. Janek Station uses the normalized approach anchor for the weather field and retains the authored 38 degree climate latitude for local heating. Barren terrain suppresses surface weather. The native terrain actor blends fog and sunlight and places the precipitation emitter slightly upwind. Existing seasonal climate, time of day and elevation feed weather. Biome placement stays stable.

This is a procedural forecast. It does not solve fluid dynamics, render a global orbital cloud texture, or model individual aircraft in different parts of the same region. The global field is evaluated on demand without storing or ticking planet-wide grids.

Run Starshatter.Terrain.GlobalFront for the spherical field and visibility checks.
