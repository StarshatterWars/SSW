# Station PA

| Setting | Audiate voice | Routine calls | Navigation calls |
|---|---|---|---|
| Orion | Alice | 9 | 71 |
| Manticore | Mark | 9 | 71 |
| GroundBase | Florence | 9 | 0 |

Each ten-minute master is a stereo environment with nine PA calls. The dry voice reels are the files without the _10min suffix. Routine clips include the two-note chime and room reflections. Announcement numbers follow Announcements.json in order.

The carrier folders also contain isolated, mono navigation calls. The first breaking-orbit line includes the ship name. Use the origin system for Departing and the destination system for Jumping and Arriving. Keep these calls out of random playback. No navigation call is embedded in the timed masters.

Run python Script/BuildStationAmbience.py then python Script/MixStationPA.py from the repository root with NumPy and imageio-ffmpeg installed. This regenerates the environments, ten-minute mixes and routine clips. To re-extract navigation takes from a saved Audiate project, run python Script/BuildNavigationPA.py with the carrier name and project directory. The extractor validates the transcript and galaxy system list.
