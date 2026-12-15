"""Add neutral, streamed fill between the red warning rows in both Orion tubes."""
import unreal as ue

layout = ue.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
lights = list(layout.get_editor_property('lights'))
for side in (-1, 1):
    for x in range(73500, 92001, 3600):
        pos = ue.Vector(x, side * 4750, -545)
        matches = [light for light in lights if light.get_editor_property('position') == pos]
        if matches:
            assert len(matches) == 1 and not matches[0].get_editor_property('alert_light')
            lamp = matches[0]
        else:
            lamp = ue.OrionLaunchLight()
            lights.append(lamp)
        lamp.set_editor_properties(dict(position=pos, intensity=7800000.0, radius=5100.0, alert_light=False))
layout.set_editor_property('lights', lights)
assert ue.EditorAssetLibrary.save_loaded_asset(layout, False)
ue.log(f'Orion launch fill installed. Total fixtures {len(lights)}')
