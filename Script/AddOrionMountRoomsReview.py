"""Add surveyed local control rooms to the Orion accommodations review."""
import json
from pathlib import Path

import unreal

MAP = '/Game/ThirdPerson/Maps/OrionAccommodationsReview'
FOLDER = 'Orion mount control rooms'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
data = Path(unreal.Paths.project_content_dir()) / 'GameData/FlightDecks/OrionMountRooms.json'
survey = json.loads(data.read_text(encoding='utf-8'))
rooms = survey['rooms']
assert len({room['mount'] for room in rooms}) == len(rooms) == 35
assert all(room['mount_offset_m'] < 10 for room in rooms)
width, depth, height = survey['dimensions_m']

assert levels.load_level(MAP)
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)

cube = assets.load_asset('/Engine/BasicShapes/Cube')
steel = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionLaunchInstancedSteel')
deck = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
assert cube and steel and deck


def spawn(cls, name, x, y, z, yaw=0):
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(x*100, y*100, z*100),
                                          unreal.Rotator(yaw=yaw))
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


def build_room(room):
    x, y, z = room['room_center_m']
    label = f"{room['type']} control / {room['mount']}"
    # Reserve an inboard personnel opening on the centerline-facing wall.
    access = -1 if y > 0 else 1

    def box(name, dx, dy, dz, size, material=steel):
        actor = spawn(unreal.StaticMeshActor, f'{label} / {name}', x+dx, y+dy, z+dz)
        actor.set_actor_scale3d(unreal.Vector(*size))
        mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
        mesh.set_static_mesh(cube)
        mesh.set_material(0, material)
        mesh.set_collision_profile_name('BlockAll')

    box('deck', 0, 0, -(height-.18)/2, (width, depth, .18), deck)
    box('ceiling', 0, 0, (height-.18)/2, (width, depth, .18))
    for edge in (-1, 1):
        box('side bulkhead', edge*(width-.16)/2, 0, 0, (.16, depth, height-.36))
    box('equipment bulkhead', 0, -access*(depth-.16)/2, 0, (width-.32, .16, height-.36))
    for edge in (-1, 1):
        box('entrance jamb', edge*2.42, access*(depth-.16)/2, 0, (2.84, .16, height-.36))
    box('entrance lintel', 0, access*(depth-.16)/2, 1.20, (2, .16, .84))
    box('control station', 0, -access*2.8, -.96, (2.8, 1, 1.32))

    actor = spawn(unreal.TextRenderActor, label, x, y+access*(depth/2+.02), z+1.10,
                  yaw=90*access)
    text = actor.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(f"{room['type'].upper()} CONTROL\n{room['mount']}")
    text.set_world_size(19)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    light_actor = spawn(unreal.PointLight, f'{label} / lighting', x, y, z+1.37)
    light = light_actor.get_component_by_class(unreal.PointLightComponent)
    light.set_intensity(460)
    light.set_attenuation_radius(480)
    light.set_cast_shadows(False)


for entry in rooms:
    build_room(entry)

assert levels.save_current_level()
unreal.log(f'ORION_MOUNT_ROOM_REVIEW saved {len(rooms)} local control rooms')
