"""Give the numbered officer wing doors one mounted number plate apiece."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
folder = 'Orion officer berth plates'
headers = [a.get_actor_bounds(False)[0] for a in scene if a.get_actor_label() == 'Officer cabin entry header']
assert len(headers) == 72
removed = 0
for actor in scene:
    source = str(actor.get_folder_path())
    if source in (folder, 'Orion officer cabin decals'):
        assert actors.destroy_actor(actor)
        if source != folder:
            removed += 1
    elif source == 'Orion berth markings' and isinstance(actor, unreal.DecalActor):
        p = actor.get_actor_location()
        if any(abs(c.x-p.x)<105 and abs(c.y-p.y)<24 and abs(c.z-p.z)<48 for c in headers):
            assert actors.destroy_actor(actor)
            removed += 1

cube = unreal.load_asset('/Engine/BasicShapes/Cube')
frame = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
face = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingLocatorDisplay')
assert cube and frame and face
numbers = set()
for center in headers:
    deck, _ = min(((10,185.8252861),(11,-234.1747139),(12,-654.1747139)),
                  key=lambda item: abs(center.z - 287.5 - item[1]))
    row = 0 if center.y < -2000 else 1
    cell = round((center.x - 48700 - 337.5) / 675.)
    number = deck * 100 + cell * 2 + row + 1
    assert number not in numbers
    numbers.add(number)
    side = 1 if row == 0 else -1
    normal = unreal.Vector(0, side, 0)
    rotation = unreal.Rotator(yaw=side * 90)
    point = center + unreal.Vector(0, side * 12, -4)
    for label, material, depth, width, height, offset in (
            ('housing', frame, 4, 134, 34, 0),
            ('face', face, 1, 126, 28, 2)):
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, point + normal * offset, rotation)
        actor.set_actor_label(f'Officer berth {number} plate {label}')
        actor.set_folder_path(unreal.Name(folder))
        actor.set_actor_scale3d(unreal.Vector(depth / 100, width / 100, height / 100))
        actor.static_mesh_component.set_static_mesh(cube)
        actor.static_mesh_component.set_material(0, material)
        actor.static_mesh_component.set_collision_profile_name('NoCollision')
        actor.static_mesh_component.set_cast_shadow(False)
    sign = actors.spawn_actor_from_class(unreal.TextRenderActor, point + normal * 3.5, rotation)
    sign.set_actor_label('Officer berth plate text')
    sign.set_folder_path(unreal.Name(folder))
    text = sign.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(f'OFFICER BERTH {number//100:02d}-{number%100:02d}')
    text.set_world_size(12)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)

assert numbers == {d*100+n for d in (10,11,12) for n in range(1,25)}
assert levels.save_current_level()
export_layout(start)
layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
marks = {str(s.get_editor_property('text')) for s in layout.get_editor_property('interior_signs')
         if str(s.get_editor_property('text')).startswith('OFFICER BERTH ')}
assert marks == {f'OFFICER BERTH {n//100:02d}-{n%100:02d}' for n in numbers}, len(marks)
unreal.log(f'ORION_OFFICER_BERTH_PLATES_BAKED count={len(marks)} retired={removed}')
