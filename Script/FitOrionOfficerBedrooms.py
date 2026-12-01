"""Fit the Living Quarters bedroom furnishings into Orion's windowless cabins."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from OrionOfficerBedroomParts import FOLDER, furniture_from_blueprint, place_bedroom

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level(MAP)
pattern = ('Two-person bunk','Berth locker','Cabin table','Cabin head privacy wall',
           'Cabin toilet','Cabin shower','Cabin shower tray')


templates = {variant:furniture_from_blueprint(variant) for variant in ('B','C')}
scene = actors.get_all_level_actors()
cabins = []
for actor in scene:
    if not isinstance(actor,unreal.TextRenderActor):
        continue
    text = str(actor.get_component_by_class(unreal.TextRenderComponent).get_editor_property('text'))
    point = actor.get_actor_location()
    if text.startswith('OFFICERS QUARTERS '):
        cabins.append((text,'C',unreal.Vector(62230,point.y-200,point.z-265),False))
    elif text.startswith('OFFICER CABIN '):
        cabins.append((text,'B',unreal.Vector(point.x-163.5,-990,point.z-238),True))
assert len(cabins)==11,cabins

for actor in scene:
    if not isinstance(actor,unreal.StaticMeshActor):
        continue
    label = actor.get_actor_label()
    folder = str(actor.get_folder_path())
    if folder.startswith(FOLDER+'/'):
        assert actors.destroy_actor(actor)
    elif label.startswith(('Ready room review / Officer cabin 1 ','Ready room review / Officer cabin 2 ')):
        if not label.endswith(('entry wall','entry header')):
            assert actors.destroy_actor(actor)
    elif folder=='Orion accommodations' and label in pattern:
        center, _ = actor.get_actor_bounds(False)
        if -5110 < center.y < -2800:
            assert actors.destroy_actor(actor)

for name,variant,origin,compact in cabins:
    place_bedroom(name, templates[variant], origin, compact)

assert levels.save_current_level()
unreal.log(f'ORION_OFFICER_BEDROOMS_SAVED cabins={len(cabins)} windowless=true')
