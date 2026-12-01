"""Correct the existing Orion accommodation signs and bake the runtime layout."""
from math import cos, radians, sin
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')

assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
cube = assets.load_asset('/Engine/BasicShapes/Cube')
display = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingLocatorDisplay')
housing = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
sign_folder = 'Orion accommodation position indicators'
assert cube and display and housing
for actor in actors.get_all_level_actors():
    folder = str(actor.get_folder_path())
    point = actor.get_actor_location()
    old_header = (folder == 'Orion interior consistency'
                  and actor.get_actor_label().startswith('Square wayfinding ')
                  and 56780 < point.x < 56840 and abs(point.y + 2000) < 5
                  and any(abs(point.z - z) < 28 for z in (507.8, 87.8, -332.2)))
    if folder == sign_folder or old_header:
        assert actors.destroy_actor(actor)


def sign_panel(label, location, yaw, width, height, lines):
    forward = unreal.Vector(cos(radians(yaw)), sin(radians(yaw)), 0)
    rotation = unreal.Rotator(yaw=yaw)
    for role, depth, face_width, face_height, offset, material in (
            ('housing', 8, width, height, 0, housing),
            ('display', 1, width - 8, height - 8, 4, display)):
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, location + forward * offset, rotation)
        actor.set_actor_label(f'{label} {role}')
        actor.set_folder_path(unreal.Name(sign_folder))
        actor.set_actor_scale3d(unreal.Vector(depth / 100, face_width / 100, face_height / 100))
        mesh = actor.static_mesh_component
        mesh.set_static_mesh(cube)
        mesh.set_material(0, material)
        mesh.set_collision_profile_name('NoCollision')
        mesh.set_cast_shadow(False)
    for i, line in enumerate(lines):
        offset = (len(lines) - 1 - 2 * i) * height / (2 * len(lines))
        actor = actors.spawn_actor_from_class(unreal.TextRenderActor,
            location + forward * 5 + unreal.Vector(0, 0, offset), rotation)
        actor.set_folder_path(unreal.Name(sign_folder))
        actor.set_actor_label(f'{label} text')
        comp = actor.get_component_by_class(unreal.TextRenderComponent)
        comp.set_text(line)
        comp.set_world_size(min(height / 3, (width - 10) / len(line)))
        comp.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        comp.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
        comp.set_text_render_color(unreal.Color(213, 241, 247, 255))


for deck, z in ((10, 185.825), (11, -234.175), (12, -654.175)):
    sign_panel(f'Deck {deck} port officer intersection',
               unreal.Vector(56820, -2000, z + 314), 0, 340, 65,
               (f'DECK {deck}  /  OFFICER BERTHING',))
    sign_panel(f'Deck {deck} officers mess intersection',
               unreal.Vector(56798, -2000, z + 314), 180, 340, 65,
               ('OFFICERS MESS  /  FORWARD',))
    for x in (50200, 52900, 55600):
        sign_panel(f'Deck {deck} port position',
                   unreal.Vector(x, -2210, z + 167), 90, 80, 80,
                   (f'DECK {deck}', 'PORT SIDE', 'OFFICER', 'BERTHING'))

decks = ('10A', '10B', '10C', '09', '09A', '08')
changes = 0
for actor in actors.get_all_level_actors():
    if not isinstance(actor, unreal.TextRenderActor):
        continue
    location = actor.get_actor_location()
    folder = str(actor.get_folder_path())
    component = actor.get_component_by_class(unreal.TextRenderComponent)
    old = str(component.get_editor_property('text'))
    if folder.startswith('Orion officer accommodation wings') and (
            (old.endswith('/  PORT SIDE') and 'OFFICER BERTHING' in old)
            or old == 'OFFICERS MESS  /  FORWARD'):
        assert actors.destroy_actor(actor)
        changes += 1
        continue
    new = old
    if folder == 'Orion accommodation infill' and old.startswith('ACCOMMODATION LEVEL '):
        index = int(old.rsplit(' ', 1)[1]) - 1
        new = f'DECK {decks[index]}  /  ACCOMMODATION'
    elif folder == 'Orion accommodation infill' and old.startswith('FREIGHT LIFT / '):
        new = 'FREIGHT LIFT / OUT OF SERVICE'
    elif folder == 'Orion interior consistency' and 63540 < location.x < 63600:
        # The port corridor serves the officers' rooms. The opposite sign
        # still correctly identifies enlisted facilities on starboard.
        if -6030 < location.y < -5970 and old in ('CREW QUARTERS /', 'CREW SERVICES /'):
            new = 'OFFICER BERTHING'
        elif abs(location.y) < 20 and old == 'OFFICERS / CREW /':
            new = 'PORT: OFFICERS'
    if new != old:
        component.set_text(new)
        changes += 1

lift_count = sum(isinstance(actor, unreal.OrionIslandElevator)
                 and str(actor.get_folder_path()) == 'Orion accommodations lifts'
                 for actor in actors.get_all_level_actors())
unreal.log(f'ORION_ACCOMMODATION_POWERED_LIFTS count={lift_count}')
assert levels.save_current_level()
export_layout(start, include_review_signs=True)
unreal.log(f'ORION_ACCOMMODATION_SIGNS_BAKED changes={changes}')
