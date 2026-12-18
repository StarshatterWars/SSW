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

## Single-layer flow and orbital imagery

Each weather sample traces one parcel upstream over four steps of up to 900 seconds. A synthetic pressure gradient, signed planetary rotation and linear drag steer the tangent wind. Reprojection keeps the trajectory on the sphere. The upstream location feeds the travelling moisture and lift fields. This approximation omits vertical convection, pressure feedback and mass conservation. Aircraft in a single region still share one visibility value.

The largest eligible planet in the mission view receives one translucent, non-colliding orbital shell. The 512 by 256 equirectangular texture uses 512 KiB before driver overhead. One worker generates the opacity field from immutable climate inputs, with a five-minute simulated refresh interval. The game thread reuses the texture and changes the lighting and longitude parameters as the planet turns. The shell is hidden on surface entry and mission exit. WorldScape stays in its fixed approach frame. Weather for an individual site also includes local humidity, elevation and explicit overrides, so the orbital mask approximates local conditions.

The material lives in /Game/Game/M_OrbitalWeather. Regenerate it with Script/CreateOrbitalClouds.py using the Unreal Python commandlet. The only scene capture is in the editor automation test Starshatter.Terrain.OrbitalWeatherRender. It saves the isolated shell to Saved/OrbitalWeather.png.

Run Starshatter.Terrain.GlobalFront for the spherical field and visibility checks.

## Time-lapse

Run the editor test Starshatter.Terrain.OrbitalWeatherRender with -RenderOffscreen and -SSWOrbitalWeatherDemo. Script/EncodeJanekWeather.ps1 accepts an FFmpeg executable via -ff. On Windows with Bahnschrift installed it produces Saved/JanekWeather.mp4. This fixed-lighting material preview uses the Janek surface texture and 192 cloud maps sampled 900 seconds apart. It excludes mission camera movement and day-night rotation.

### Two solar days on Janek

The game catalog uses a 15 degree obliquity for Janek. This is a design choice independent of the orbital inclination. Rotation is 20 hours relative to the stars. Subtracting the mean orbital angular velocity gives a mean solar day of 20.051 Terellian hours.

For the day and night version, run Starshatter.Terrain.OrbitalWeatherRender with -RenderOffscreen -SSWOrbitalWeatherDemo -SSWJanekDayNight. The editor reads the radius, rotation and tilt from DT_Planets. Script/CreateJanekSolarPreview.py generates its editor-only surface material. Script/EncodeJanekLinkedIn.ps1 -DayNight produces Saved/Janek-Two-Days-LinkedIn.mp4.

The camera stays above the same equatorial longitude. The clip starts at local noon and northern summer solstice. Its clock divides each mean solar day into 24 local hours. The preview uses mean orbital motion over the two days, with the same sun direction on the terrain and the clouds. Gameplay uses the seasonal orbital solver.
