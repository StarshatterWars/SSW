"""Add visible interior fixtures and local fill behind Orion's review windows."""
from collections import defaultdict
import json
from pathlib import Path

import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion window interior lighting'
MATERIAL = '/Game/Models/Orion/Windows/M_OrionWindowInteriorFixture'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
edit = unreal.MaterialEditingLibrary
assert levels.load_level(MAP)
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)

fixture = assets.load_asset(MATERIAL) if assets.does_asset_exist(MATERIAL) else None
if not fixture:
    folder, name = MATERIAL.rsplit('/', 1)
    fixture = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, folder, unreal.Material, unreal.MaterialFactoryNew())
    glow = edit.create_material_expression(fixture, unreal.MaterialExpressionConstant3Vector, -240, 0)
    glow.set_editor_property('constant', unreal.LinearColor(4.1, 4.45, 4.8, 1))
    assert edit.connect_material_property(glow, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(fixture)
    assert assets.save_loaded_asset(fixture)
cube = assets.load_asset('/Engine/BasicShapes/Cube')
assert fixture and cube


def spawn(cls, label, position):
    actor = actors.spawn_actor_from_class(cls, position)
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


rows = defaultdict(list)
source = Path(unreal.Paths.project_dir()) / 'ArtSource/Assets/Orion/Windows'
for section, expected, depth in (('dorsal', 36, 2.85), ('forward', 88, 3.9), ('bridge', 16, 5.5),
                                 ('forward_bridge', 44, 3.3), ('supplemental', 86, 3.9)):
    panes = json.loads((source / f'{section}_windows.json').read_text(encoding='utf-8'))
    assert len(panes) == expected, section
    for pane in panes:
        side = pane['side']
        center = (pane['low']+pane['high'])/2
        rise = (pane['high']-pane['low'])*(.12 if section == 'dorsal' else .29)
        recess = 7.0 if section == 'forward_bridge' and pane['deck'] in (2, 3) else depth
        y = pane['interiorY'] + rise*pane['slopeYPerZ'] - side*recess
        # Position behind the actual sloped reveal, near the upper third.
        diffuser = unreal.Vector(pane['x']*100, y*100, (center+rise)*100)
        actor = spawn(unreal.StaticMeshActor, f'{section.title()} recessed window fixture', diffuser)
        actor.set_actor_scale3d(unreal.Vector(pane['width']*.70, .28, .76 if section == 'dorsal' else .16))
        mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
        mesh.set_static_mesh(cube)
        mesh.set_material(0, fixture)
        mesh.set_collision_profile_name('NoCollision')
        rows[section, side, round(center)].append(diffuser)
fills = 0
for (section, side, _), row in rows.items():
    row.sort(key=lambda point: point.x)
    dorsal = section == 'dorsal'
    # One shadowless fill per bay keeps the light count below the pane count.
    stride = 2 if dorsal else 3
    for start in range(0, len(row), stride):
        bay = row[start:start+stride]
        if bay[-1].x-bay[0].x > 2600:
            positions = bay
        else:
            positions = [unreal.Vector(sum(point.x for point in bay)/len(bay), bay[0].y, bay[0].z)]
        for point in positions:
            light_actor = spawn(unreal.PointLight, 'Window bay fill',
                                unreal.Vector(point.x, point.y-side*80, point.z+20))
            light = light_actor.get_component_by_class(unreal.PointLightComponent)
            light.set_editor_property('intensity_units', unreal.LightUnits.LUMENS)
            light.set_intensity(3200 if dorsal else 1800)
            light.set_attenuation_radius(1750 if dorsal else 1150)
            light.set_light_color(unreal.LinearColor(.91, .95, 1, 1))
            light.set_cast_shadows(False)
            fills += 1

assert levels.save_current_level()
unreal.log(f'ORION_WINDOW_INTERIOR_LIGHTING {sum(map(len, rows.values()))} recessed fixtures and {fills} window-bay fill lights')
