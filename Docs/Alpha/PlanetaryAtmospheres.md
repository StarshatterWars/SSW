# Atmospheres and ground ATIS

The climate bake writes each planet or moon's reference atmosphere into Content/GameData/Galaxy/planet_biomes.json. Run python -B Script/BakePlanetClimates.py after changing orbit or climate inputs. Run python -B Script/BuildVoiceBatch.py followed by python -B Script/CheckAtmospheres.py to validate the data and shared recording sheet. The climate catalog loads once per process.

## Physical inputs and assumptions

Gravity is GM/r² from catalog kilograms and metres. Reference pressure is gravity times assumed gas mass per unit area. The catalog cannot determine gas inventory from gravity alone. SSW-1 assumes Earth's column for M and L, 65 percent for H, 30 percent for K, 80 percent for wet P and twice Earth's for N. Airless rock and bare ice have no weather column. Jarnell has an Earth-normal datum. Gas giants have a one-bar cloud reference and no surface station. SSW assumes a dry air gas constant of 287.05 J/kg/K for terrestrial columns. Ideal-gas density and the local isothermal scale height describe the reference layer only.

The pressure bands in EAtmosphereType adapt the Babylon 5 Galactic Guide, PDF pages 15–16. SSW closes gaps between the printed ranges, uses Airless at zero, and keeps gas giants separate. A pressure category does not determine composition. The sealed habitat flag is a conservative planning rule for non-M/L surfaces or pressure outside 0.7–1.3 Earth atmospheres. The flag does not build domes, alter existing geometry or certify breathability. Volante's hostile exterior remains distinct from the inhabited biodomes.

## Weather

The moving front produces a pressure anomaly shared by orbital and ground observers. A tangential pressure gradient contributes wind. The model derives water vapour mixing ratio from source humidity, reference pressure and source temperature. It partitions moisture into vapour and condensate at local pressure and temperature, using liquid saturation above freezing and ice below. The moisture budget is per sample. There is no persistent water-cycle grid or atmospheric chemistry simulation. Dust uses the dry forecast. Airless bodies have no exterior rain, clouds or wind in the calculated forecast.

A site uses actual terrain metres and a 6.5 K/km reference lapse rate. QFE is local pressure at the field. The pilot setting reduces QFE back to the planetary datum with a 15 C standard reference and the local gravity. Visibility is estimated from game visibility and fog. ATIS uses the same forecast as the field. Scripted weather without a moving front uses preset pressure offsets.

## Radio

On a ground mission choose Request ATIS for the selected friendly recovery field. Letters advance every 1/24 of the mean local solar day from the common simulation epoch. Alpha follows Zulu without resetting at midnight. The reported observation time uses the shared simulation clock. The sequence includes wind, visibility, weather, cloud heights in feet above ground, Celsius temperature and dew point, altimeter and the authored recovery runway when available. No ATIS is provided by carriers. The HUD works before recording. Audio requires a complete set of matching clips for that transmission.

## References

- [NASA Glenn atmospheric model](https://www.grc.nasa.gov/www/k-12/airplane/atmosmet.html)
- [National Weather Service pressure definitions](https://www.weather.gov/bou/pressure_definitions)
- [WMO measurement of humidity](https://www.weather.gov/media/epz/mesonet/CWOP-WMO8.pdf#page=117)
- [FAA automatic terminal information service](https://www.faa.gov/Air_Traffic/publications/atpubs/atc_html/chap2_section_9.html)

## Multiplayer data

The universe service loads the baked climate catalog after computing the historical world identity. Each system exposes a separate weatherVersion, each non-stellar body the atmosphere record and climate forcing. The weatherSeed uses the same CRC32 byte order as the UE system/body key. Private Ops lists the baseline in Geography under Planets and moons. Live local readings are still calculated in Unreal. The service does not yet publish an authoritative regional ATIS issue or storm checkpoint.
