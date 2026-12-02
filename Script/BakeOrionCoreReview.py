"""Install the edited core review in live Orion while preserving the flight spawn."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout
from OrionCorridorFinishes import CEILING, MATTE, apply_crew_finish, apply_wall

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
matte = assets.load_asset(MATTE)
charcoal = assets.load_asset(CEILING)
assert matte and charcoal

# The baked carrier renders these materials on instanced meshes.
for material in (matte, charcoal):
    if not material.get_editor_property("used_with_nanite"):
        material.set_editor_property("used_with_nanite", True)
        unreal.MaterialEditingLibrary.recompile_material(material)
        assert assets.save_loaded_asset(material)


def finish_crew_areas(map_name):
    assert levels.load_level("/Game/ThirdPerson/Maps/" + map_name)
    walls = ceilings = 0
    for actor in actors.get_all_level_actors():
        wall_slots, ceiling_slots = apply_crew_finish(actor, matte, charcoal)
        walls += wall_slots
        ceilings += ceiling_slots
    assert walls > 0 and ceilings > 0, (map_name, walls, ceilings)
    unreal.log(f"ORION_CREW_FINISH map={map_name} wall_slots={walls} ceiling_slots={ceilings}")


finish_crew_areas("OrionOfficerApartment")
assert levels.save_current_level()

finish_crew_areas("OrionReadyRoomReview")
player_start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
                 if isinstance(actor, unreal.PlayerStart))
assert levels.save_current_level()

finish_crew_areas("OrionCentralCoreReview")
slots = sum(apply_wall(actor, matte) for actor in actors.get_all_level_actors())
assert slots > 150, slots
assert levels.save_current_level()
unreal.log(f"ORION_LIVE_MATTE_WALLS slots={slots}")
export_layout(player_start)
