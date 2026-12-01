"""Reuse Orion's powered passenger lift for two adjacent-deck routes."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionAccommodationsReview'
FOLDER = 'Orion accommodations lifts'
MEZZ = -2.341747139
TRAVEL = 4.2
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level(MAP)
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


def box(name, x, y, z, dx, dy, dz, material=steel):
    actor = spawn(unreal.StaticMeshActor, name, x, y, z)
    actor.set_actor_scale3d(unreal.Vector(dx, dy, dz))
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(cube)
    component.set_material(0, material)
    component.set_collision_profile_name('BlockAll')


scene = actors.get_all_level_actors()
walls = [actor for actor in scene if actor.get_actor_label().startswith('Outer corridor bulkhead')]
for actor in scene:
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)

for side, bottom, name in ((-1, MEZZ, 'Port lift to Deck 10'),
                           (1, MEZZ-TRAVEL, 'Starboard lift to Deck 12')):
    y = side*7.5
    for z in (bottom, bottom+TRAVEL):
        # Keep the source wall's long segment so this is also safe to rerun.
        wall, = [actor for actor in walls if actor.get_actor_location().y*side > 1000
                 and abs(actor.get_actor_location().z/100-z-1.8) < .05]
        position = wall.get_actor_location()
        scale = wall.get_actor_scale3d()
        position.y = side*(64+9.24)*50
        scale.y = 64-9.24
        wall.set_actor_location(position, False, False)
        wall.set_actor_scale3d(scale)
        box(name+' near jamb', 635.91, side*(3+5.76)/2, z+1.8, .18, 5.76-3, 3.6)
        box(name+' lintel', 635.91, y, z+3.15, .18, 3.48, .9)
        box(name+' threshold', 636.10, y, z-.10, .22, 3.48, .2, deck)
        actor = spawn(unreal.TextRenderActor, name+' direction', 635.68, y, z+2.92, 180)
        label = actor.get_component_by_class(unreal.TextRenderComponent)
        label.set_text('LIFT / DECKS 10–11' if side < 0 else 'LIFT / DECKS 11–12')
        label.set_world_size(19)
        label.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)

    box(name+' rear shaft wall', 640.28, y, bottom+3.57, .14, 3.58, 7.56)
    for edge in (-1, 1):
        box(name+' shaft side', 638.20, y+edge*1.73, bottom+3.57, 4.32, .13, 7.56)
        box(name+' door pocket', 636.17, y+edge*1.26, bottom+3.57, .07, .92, 7.56)
    box(name+' shaft ceiling', 638.2, y, bottom+7.35, 4.32, 3.58, .18)
    box(name+' shaft base', 638.2, y, bottom-.21, 4.32, 3.58, .20)

    lift = spawn(unreal.OrionIslandElevator, name, 638.14, y, bottom-.10, 180)
    lift.set_editor_property('travel_centimeters', TRAVEL*100)
    lift.set_editor_property('speed_centimeters', 150)
    platform = lift.get_editor_property('platform')
    platform.set_static_mesh(cube)
    platform.set_material(0, deck)
    platform.set_relative_scale3d(unreal.Vector(4.02, 3.28, .20))
    for gate, height in (('lower_gate', 65), ('upper_gate', TRAVEL*100+65)):
        panel = lift.get_editor_property(gate)
        panel.set_static_mesh(cube)
        panel.set_material(0, steel)
        panel.set_relative_scale3d(unreal.Vector(.10, 3.4, 1.1))
        panel.set_relative_location(unreal.Vector(200, 0, height), False, True)
    for leaf, offset in (('cabin_door_port', -123), ('cabin_door_starboard', 123)):
        panel = lift.get_editor_property(leaf)
        panel.set_static_mesh(cube)
        panel.set_material(0, steel)
        panel.set_relative_scale3d(unreal.Vector(.065, .8, 2.6))
        panel.set_relative_location(unreal.Vector(184, offset, 140), False, True)

assert levels.save_current_level()
unreal.log('ORION_ACCOMMODATIONS_LIFTS saved two powered passenger lifts across Decks 10–12')
