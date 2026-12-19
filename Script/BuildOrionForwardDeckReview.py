"""Build the editable hull-wide deck reservations over the accommodations review."""
from pathlib import Path
import os
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.dont_write_bytecode = True
from OrionForwardDeckLayout import ENGINEERING_CATWALK_M, ENGINEERING_GALLERY_M, ZONES

BASE = '/Game/ThirdPerson/Maps/OrionAccommodationsReview'
MAP = '/Game/ThirdPerson/Maps/Orion' + (
    'CentralCoreReview' if os.environ.get('SSW_UPDATE_ORION_CORE_RESERVATIONS') == '1' else 'ForwardDeckReview')
FOLDER = 'Orion forward deck reservations'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
if assets.does_asset_exist(MAP):
    assert levels.load_level(MAP)
    for actor in actors.get_all_level_actors():
        if str(actor.get_folder_path()).startswith(FOLDER):
            assert actors.destroy_actor(actor)
else:
    assert levels.new_level_from_template(MAP, BASE)

cube = assets.load_asset('/Engine/BasicShapes/Cube')
steel = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
material = assets.load_asset('/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidanceIdle')
assert cube and steel and material
colors = {'command': (137, 210, 255), 'flight': (255, 183, 78),
          'crew': (165, 245, 198), 'rec': (194, 174, 255), 'support': (255, 220, 126),
          'circulation': (158, 219, 239)}


def make_zone(number, title, bounds, role):
    x0, x1, y0, y1, z, height = bounds
    if role == 'circulation':
        name = 'Vertical circulation'
    else:
        name = 'Aft engineering' if number is None else f'Deck {number:02d}'
    folder = unreal.Name(f'{FOLDER}/{name}')

    def spawn(cls, label, x, y, height):
        actor = actors.spawn_actor_from_class(cls, unreal.Vector(x*100, y*100, height*100))
        actor.set_actor_label(f'{title} / {label}')
        actor.set_folder_path(folder)
        return actor

    def strip(label, x, y, height, length, width, depth, surface=material):
        actor = spawn(unreal.StaticMeshActor, label, x, y, height)
        actor.set_actor_scale3d(unreal.Vector(length, width, depth))
        component = actor.get_component_by_class(unreal.StaticMeshComponent)
        component.set_static_mesh(cube)
        component.set_material(0, surface)
        component.set_collision_profile_name('NoCollision')

    # Keep the in-game floors in existing areas visible. The other floors are
    # deliberately schematic and have no collision until detailed connections fit.
    if role != 'circulation' and number not in (1, 2, 8, 9, 14):
        floor_ranges = ((y0, y1),)
        if number == 3 and y0 < -3 and y1 > 3:
            floor_ranges = ((y0, -3), (3, y1))
        for lower_y, upper_y in floor_ranges:
            strip('white-box deck', (x0+x1)/2, (lower_y+upper_y)/2, z-.10,
                  x1-x0, upper_y-lower_y, .20, steel)
    if bounds == ENGINEERING_GALLERY_M:
        aft, forward, inner, outer, floor, _ = ENGINEERING_CATWALK_M
        # Reference rails entirely outside the required clear lane.
        for y in (inner-.04, outer+.04):
            strip('Catwalk clear boundary', (aft+forward)/2, y, floor+1.1, forward-aft, .08, .08)
    for level, caption in ((z+.035, 'deck datum'), (z+height, 'ceiling datum')):
        for x in (x0, x1):
            strip(caption, x, (y0+y1)/2, level, .16, y1-y0, .08)
        for y in (y0, y1):
            strip(caption, (x0+x1)/2, y, level, x1-x0, .16, .08)
    for x in (x0, x1):
        for y in (y0, y1):
            strip('headroom', x, y, z+height/2, .15, .15, height)

    actor = spawn(unreal.TextRenderActor, 'zone name', (x0+x1)/2, (y0+y1)/2, z+height/2)
    text = actor.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(f'{name.upper()}\n{title.upper()}')
    text.set_world_size(75)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    text.set_text_render_color(unreal.Color(*colors[role], 255))


for zone in ZONES:
    make_zone(*zone)

assert levels.save_current_level()
unreal.log(f'ORION_FORWARD_DECK_REVIEW saved {len(ZONES)} zones across 14 decks and the aft engineering reserve')
