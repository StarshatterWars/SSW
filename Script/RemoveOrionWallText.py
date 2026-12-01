"""Remove loose lettering from the Orion review and its baked live interior."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout, is_mounted_interior_sign

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
removed = 0
for actor in actors.get_all_level_actors():
    if isinstance(actor, unreal.TextRenderActor) and not is_mounted_interior_sign(actor):
        assert actors.destroy_actor(actor), actor.get_actor_label()
        removed += 1
mounted = [actor for actor in actors.get_all_level_actors()
           if isinstance(actor, unreal.TextRenderActor)]
assert mounted and all(is_mounted_interior_sign(actor) for actor in mounted)
assert levels.save_current_level()
export_layout(start)

layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
signs = layout.get_editor_property('interior_signs')
assert len(signs) == len(mounted), (len(signs), len(mounted))
assert any(t.get_editor_property('screen') == unreal.OrionReadyRoomScreen.WAYFINDING
           for t in layout.get_editor_property('terminals'))
unreal.log(f'ORION_WALL_TEXT_REMOVED loose={removed} mounted={len(signs)}')
