"""Fit standard double sliding bulkheads to the verified Deck 10 engineering passage."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
folder = unreal.Name('Orion corridor bulkheads')
blueprint = '/Game/ThirdPerson/OrionWayfinding/Circulation/BP_OrionCorridorWall_DoubleDoor'
door = unreal.load_class(None, f'{blueprint}.BP_OrionCorridorWall_DoubleDoor_C')
stripe = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandOrange')
assert door and stripe
for actor in actors.get_all_level_actors():
    if actor.get_folder_path() == folder:
        assert actors.destroy_actor(actor)

for x, label in ((-14500., 'D10 / ENGINEERING ACCESS'), (-27500., 'D10 / MIDSHIP BULKHEAD'),
                 (-41400., 'D10 / AFT BULKHEAD')):
    panel = actors.spawn_actor_from_class(door,unreal.Vector(x,0,185.8252861),unreal.Rotator(yaw=90))
    assert panel
    panel.set_actor_label(label)
    panel.set_folder_path(folder)
    panel.set_editor_property('has_double_door',True)
    panel.set_editor_property('normally_open',True)
    panel.set_editor_property('door_label',unreal.Text(label))
    panel.set_editor_property('stripe_material',stripe)

start, = [a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart)]
assert levels.save_current_level()
export_layout(start)
live = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
mounts = live.get_editor_property('door_panels')
assert sum(str(p.get_editor_property('door_label')).startswith('D10 / ') for p in mounts)==3
unreal.log('ORION_D10_CORRIDOR_BULKHEADS_BAKED count=3')
unreal.SystemLibrary.quit_editor()
