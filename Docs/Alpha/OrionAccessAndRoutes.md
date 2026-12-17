# Orion doors and recorded walks

## Shipboard access

The normal career posting is Flight. A restricted hatch checks both the saved duty department and the current rank. Public areas, medical triage and training remain accessible. Entry restrictions do not apply when leaving. The berth keypad and sealed EVA doors retain their own controls.

To change a posting from trusted single-player career code, call `UOrionDuty::PostPlayer` with the loaded player subsystem and a department. The regular save cycle persists the change. The same department controls the existing personal weapons entitlement. NPCs use their own `UOrionDuty` component. On-foot pilots default to Flight at Ensign. A crew member without credentials cannot initiate restricted entry.

The default policy and per-room exceptions are in `Script/OrionDoorRules.py`. Regenerate the compiled table after changing door or room anchors. Positions are centimetres relative to the launch bay. The inward normal points into the room. Check physical hatches against the layout before changing the sign.

| Area | Required posting | Minimum rank ID |
| --- | --- | --- |
| Planning and aviation equipment | Flight | 1 |
| Duty offices and records | Command | 2 |
| Crew administration | Command | 1 |
| Research labs | Research | 1 |
| Medical stores | Medical | 1 |
| Engineering workshop, damage control stores and environmental plant | Engineering | 1 |
| Power distribution | Engineering | 2 |
| Freight office | Logistics | 1 |

In standalone Development with Combat Debug Mode enabled, face a restricted hatch at interaction distance and press Shift+X. The override expires when you cross the threshold or leave the approach zone. It cannot override a berth keypad, sealed EVA lock or unfinished room. Other players cannot use this career profile as a network credential.

## Recording

Use the developer console aboard Orion in a standalone Development game. Start a take with `Orion.Route.Start Bridge01` and finish it with `Orion.Route.Stop`. Use a new alphanumeric name each time. Underscores and hyphens are allowed. The recorder samples the camera and the player's feet separately at up to 30 Hz. The CSV in `Saved/Routes` contains carrier-relative positions in centimetres and elapsed seconds.

For a camera replay, copy the take from the client save directory to the project's `Saved/Routes` if needed. Run the following in the Unreal Python console.

```python
from pathlib import Path
import unreal
exec((Path(unreal.Paths.project_dir()) / "Script/OrionRouteSequence.py").read_text(encoding="utf-8-sig"))
import_take("Bridge01")
```

Open the generated Level Sequence under `/Game/Orion/Routes`. Use the launch bay as its transform origin. The sequence contains a camera cut, movement and field of view. Render the video separately. The route does not record world simulation or sound.

For a patrol rehearsal, use the Development launcher argument `-OrionPatrolRoute=Bridge01`. This replaces only the starboard Deck 11 watch for that standalone session. Record a continuous walk on a loaded, walkable deck with no jumps between areas. Invalid routes fall back to the original watch. Rehearsal follows the recorded waypoints and checks for blocking pawns and missing floor.

## Interior standard

Orion personnel bulkheads are 18 cm thick. Keep the original centerline and match the collision thickness to the finish. The 16.2 cm single hatch leaf has 9 mm clearance per side inside a centered 18 cm pocket. Preserve wider housings for double and heavy blast doors. Recessed deck stripes still indicate the deck.

The branch name and text color indicate room ownership independently of access permissions. Command is gold, Flight is blue, Research is violet, Engineering is amber, Medical is mint, Security is coral, Logistics is turquoise and MWR is pink. Shipboard signs and the room index use the same labels.

## Permanent room partitions

Run `python Script/OrionPartitions.py` to check the spacing rules. In Unreal, run `Script/FitOrionWallStations.py` with `-OrionPartitions` to preview the fit. Include `-OrionFitWrite` to bake it. Repeat the preview and check for zero new instances. Existing screens stay in the shell, so review the original placements before changing a room layout.

The steel screens are 18 cm thick and 2.4 m high. The shell carries their collision, navy stripe and kick plate independently of furniture streaming. Room records store the rectangles in room-local centimetres as `partitions_local_cm`. The fit keeps an open approach, a cross aisle and at least 95 cm between screens and measured furniture footprints. It skips side entrances, sealed areas, multi-actor rooms and rooms without enough free space.
