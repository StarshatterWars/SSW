"""Install the edited core review in live Orion while preserving the flight spawn."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout
from OrionCorridorFinishes import MATTE, apply_wall

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level("/Game/ThirdPerson/Maps/OrionReadyRoomReview")
player_start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
                 if isinstance(actor, unreal.PlayerStart))
assert levels.load_level("/Game/ThirdPerson/Maps/OrionCentralCoreReview")
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
matte = assets.load_asset(MATTE)
assert matte
if not matte.get_editor_property("used_with_nanite"):
    matte.set_editor_property("used_with_nanite", True)
    unreal.MaterialEditingLibrary.recompile_material(matte)
    assert assets.save_loaded_asset(matte)
slots = sum(apply_wall(actor, matte) for actor in actors.get_all_level_actors())
assert slots > 150, slots
assert levels.save_current_level()
unreal.log(f"ORION_LIVE_MATTE_WALLS slots={slots}")
export_layout(player_start, include_review_signs=True)
