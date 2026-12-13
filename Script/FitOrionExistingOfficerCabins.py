"""Restore the Blueprint fit-out in the existing Deck 11 officer cabins."""
from collections import Counter
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
classes = {
    'BP_OrionJuniorOfficerQuarters_C': 'junior',
    'BP_OrionSeniorOfficerQuarters_C': 'senior',
}
fields = ('furnishings', 'interior_doors', 'has_monitor')
folder = 'Orion Deck 11 connector quarters'
unfurnished = unreal.Name('OrionUnfurnished')
scene = actors.get_all_level_actors()
fitted = Counter()
for room in scene:
    kind = classes.get(room.get_class().get_name())
    if kind is None or str(room.get_folder_path()) != folder:
        continue
    defaults = unreal.get_default_object(room.get_class())
    assert defaults.get_editor_property('furnishings'), kind
    if unfurnished in room.tags:
        room.modify()
        for field in fields:
            room.set_editor_property(field, defaults.get_editor_property(field))
        room.tags = [tag for tag in room.tags if tag != unfurnished]
        room.rebuild_furnishings()
    assert room.get_editor_property('furnishings'), room.get_actor_label()
    fitted[kind] += 1
assert fitted == {'junior': 6, 'senior': 2}, fitted
start, = [a.get_actor_transform() for a in scene if isinstance(a, unreal.PlayerStart)]
assert levels.save_current_level()
export_layout(start)
layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
live = Counter()
for room in layout.get_editor_property('officer_quarters'):
    kind = classes.get(room.get_editor_property('room_class').get_name())
    if kind is not None and not room.get_editor_property('unfurnished'):
        live[kind] += 1
assert live == fitted, (live, fitted)
unreal.log(f'ORION_OFFICER_CABINS_FURNISHED {dict(live)}')
