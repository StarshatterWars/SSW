"""Add the Living Quarters markings and deck-numbered IDs to Orion berth entries."""
from collections import defaultdict
import re
import unreal

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
root = '/Game/SciFiOrionMarsLivingQuarters'
block = assets.load_asset(root+'/Materials/MI_Decal_Block_Lines')
assert block
folder = 'Orion berth markings'
sequence = defaultdict(int)
entries = []
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == folder:
        assert actors.destroy_actor(actor)
        continue
    if not isinstance(actor,unreal.TextRenderActor):
        continue
    label = actor.get_actor_label()
    source = re.fullmatch(r'Orion numbered berth source / ([0-9]+) / (CREW|OFFICER)',label)
    if not source and not any(mark in label for mark in ('OFFICER CABIN','OFFICERS QUARTERS',
                                           'CREW QUARTERS','CREW SERVICES sign','crew berth number')):
        continue
    component = actor.get_component_by_class(unreal.TextRenderComponent)
    caption = str(component.get_editor_property('text'))
    match = re.fullmatch(r'OFFICER CABIN (\d{4})',label)
    deck = re.search(r'QUARTERS (\d+)-',label)
    if source:
        number = int(source.group(1))
    elif match:
        number = int(match.group(1))//100
    elif deck:
        number = int(deck.group(1))
    elif caption.startswith(('OFFICER CABIN ','M-04  OFFICER CABIN')):
        number = 11
    else:
        continue
    side = source.group(2) if source else ('CREW' if caption.startswith('CREW QUARTERS') else 'OFFICER')
    entries.append((number,side,actor,component))
assert len(entries)>80,len(entries)
for number,side,actor,component in sorted(
        entries,key=lambda entry:(entry[0],entry[2].get_actor_location().x,entry[2].get_actor_location().y)):
    sequence[number] += 1
    berth = f'{number:02d}-{sequence[number]:02d}'
    component.set_text(f'{side} BERTH  {berth}')
    actor.set_actor_label(f'Orion numbered berth source / {number} / {side}')
    rotation = actor.get_actor_rotation()
    # Project the pack's block marking beside the deck-specific number.
    position = actor.get_actor_location() + actor.get_actor_right_vector()*56
    decal = actors.spawn_actor_from_class(unreal.DecalActor,position,rotation)
    decal.set_actor_label(f'Berth {berth} / Living Quarters marking')
    decal.set_folder_path(unreal.Name(folder))
    decal_component = decal.get_component_by_class(unreal.DecalComponent)
    decal_component.set_decal_material(block)
    decal_component.set_editor_property('decal_size',unreal.Vector(18,12,12))
assert levels.save_current_level()
unreal.log(f'ORION_BERTH_MARKINGS_SAVED {dict(sequence)}')
