"""Bake local lights at the aft watch and shop thresholds. Pass -ApplyWatchLights to save."""
import unreal as ue

layout = ue.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
lights = list(layout.get_editor_property('lights'))
save = '-ApplyWatchLights' in ue.SystemLibrary.get_command_line().split()
targets = []
for side in (-1, 1):
    # Cover the gap between operations desks and the outboard circulation route.
    for x in (-71700, -70100, -68500):
        targets.append(((x, side * 2380, 20030), 6900, 1450))
    # Light the corridor-facing placard from above eye level, below the lintel ceiling.
    for x in (57500, 60700, 64000):
        targets.append(((x, side * 12020, -1754.174714), 1450, 510))

changed = 0
for xyz, intensity, radius in targets:
    pos = ue.Vector(*xyz)
    matches = [f for f in lights if not f.get_editor_property('alert_light')
               and (f.get_editor_property('position') - pos).length() < 0.25]
    assert len(matches) <= 1, xyz
    if matches:
        f = matches[0]
        if f.get_editor_property('intensity') == intensity and f.get_editor_property('radius') == radius:
            continue
    else:
        f = ue.OrionLaunchLight()
        lights.append(f)
    f.set_editor_properties(dict(position=pos, intensity=intensity, radius=radius))
    changed += 1
if save and changed:
    layout.set_editor_property('lights', lights)
    assert ue.EditorAssetLibrary.save_loaded_asset(layout, False)
ue.log(f'WATCH_LIGHTS targets={len(targets)} changed={changed} save={save}')
