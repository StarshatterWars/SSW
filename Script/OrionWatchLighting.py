"""Bake local lights at the aft watch and shop thresholds. Pass -ApplyWatchLights to save."""
import unreal as ue

layout = ue.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
lights = list(layout.get_editor_property('lights'))
save = '-ApplyWatchLights' in ue.SystemLibrary.get_command_line().split()
targets = []
for side in (-1, 1):
    # Cover the gap between operations desks and the outboard circulation route.
    for x in (-71700, -70100, -68500):
        targets.append(((x, side * 2380, 20030), 4200, 1000))
    # Light the corridor-facing placard from above eye level, below the lintel ceiling.
    for x in (57500, 60700, 64000):
        targets.append(((x, side * 12020, -1754.174714), 1450, 510))

# Reuse the corridor wash cadence along both rows and the existing overhead anchor points.
for side in (-1,1):
    for y in (1200,2200):
        for x in (-70900,-69300):
            targets.append(((x,side*y,20050),4200,1000))
        for x in range(-71600,-68599,300):
            targets.append(((x,side*y,19972),679,1000))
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

# Check the saved asset in a new process. Never validate the in-memory edits.
def check_deck(deck):
    assert not save and not changed, "Reload the saved layout before verification"
    sources = [ue.Vector(*xyz) for xyz, _, _ in targets if (xyz[2] > 0) == (deck == 2)]
    assert len(sources) == (58 if deck == 2 else 6)
    if deck == 2:
        # Check the work surfaces and a continuous path past both banks.
        samples = [ue.Vector(x, s * y, z) for s in (-1, 1)
                   for x in range(-71700, -68499, 50)
                   for y, z in ((2200, 19790), (2500, 19700))]
        radius = 1000
    else:
        samples = []
        for sign in layout.get_editor_property('interior_signs'):
            text = str(sign.get_editor_property('text'))
            if text.startswith(('D13-S-', 'D13-P-')):
                tr = sign.get_editor_property('transform')
                normal = tr.rotation.rotator().get_forward_vector()
                lamp = min(sources, key=lambda a: (a - tr.translation).length())
                assert (lamp - tr.translation).dot(normal) > 0, text
                samples.append(tr.translation)
        assert len(samples) == 6, samples
        radius = 510
    distances = [min((v - p).length() for p in sources) for v in samples]
    assert max(distances) < radius
    ue.log(f'LIGHT_CHECK deck={deck} samples={len(samples)} max_cm={max(distances):.1f} radius_cm={radius}')

for deck in (2, 13):
    if f'-CheckWatchDeck{deck}' in ue.SystemLibrary.get_command_line().split():
        check_deck(deck)
