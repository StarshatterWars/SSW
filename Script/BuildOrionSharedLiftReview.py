"""Build enlarged ready and recovery lift rooms in an isolated Unreal review level."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.dont_write_bytecode = True
from OrionFighterTransferLayout import LOWER, RECOVERY_LOWER, layout
from ImportProximaLiftMarkings import import_proxima_decals

BASE = "/Game/ThirdPerson/Maps/OrionForwardWindowsReview"
MAP = "/Game/ThirdPerson/Maps/OrionSharedLiftReview"
FOLDER = "Lower fighter transfer deck"
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
if assets.does_asset_exist(MAP):
    assert levels.load_level(MAP)
    for actor in actors.get_all_level_actors():
        if actor.get_folder_path() == unreal.Name(FOLDER):
            assert actors.destroy_actor(actor)
else:
    assert levels.new_level_from_template(MAP, BASE)

cube = assets.load_asset('/Engine/BasicShapes/Cube')
steel = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionLaunchInstancedSteel')
wall = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
accent = assets.load_asset('/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidanceIdle')
assert cube and steel and wall and accent
materials = {'deck': steel, 'wall': wall, 'lift': steel, 'equipment': wall, 'mark': accent}


def position(point):
    return unreal.Vector(*(value*100 for value in point))


pieces, lights = layout(shared_lifts=True)
assert [piece['size'][:2] for piece in pieces if piece['kind']=='lift'] == [(90.,60.)]*4
marking = import_proxima_decals()

def decal(label, x, y, z, long_size, cross_size, yaw, material):
    actor = actors.spawn_actor_from_class(unreal.DecalActor, position((x,y,z+.025)),
                                          unreal.Rotator(pitch=-90,yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    component = actor.get_component_by_class(unreal.DecalComponent)
    component.set_editor_property('decal_size',unreal.Vector(10,cross_size*50,long_size*50))
    component.set_decal_material(material)

for part in pieces:
    if part['kind'] == 'lift':
        x,y,z = part['center']
        floor = z + part['size'][2]/2
        landing = RECOVERY_LOWER if 'recovery' in part['name'] else LOWER
        actor = actors.spawn_actor_from_class(unreal.OrionAircraftLift,position((x,y,floor)))
        actor.set_actor_label(part['name'])
        actor.set_folder_path(unreal.Name(FOLDER))
        actor.set_editor_property('travel_centimeters',(floor-landing)*100)
        actor.set_editor_property('preview_cycle',True)
        actor.get_editor_property('platform').set_material(0,steel)
        for side in (-1,1):
            for segment in range(6):
                decal('Proxima caution band', x-37.5+segment*15., y+side*31.25,
                      floor,15.,3.5,0,marking['CautionBand'])
        decal('Proxima do not enter',x-47.,y,floor,20.,9.,90,marking['DoNotEnter'])
        continue
    pitch, roll = part['rotation']
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, position(part['center']),
                                        unreal.Rotator(pitch=pitch, roll=-roll))
    actor.set_actor_label(part['name'])
    actor.set_folder_path(unreal.Name(FOLDER))
    actor.set_actor_scale3d(unreal.Vector(*part['size']))
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(cube)
    component.set_material(0, materials[part['kind']])
    component.set_collision_profile_name('NoCollision' if part['kind']=='mark' else 'BlockAll')

for name, point in lights:
    actor = actors.spawn_actor_from_class(unreal.PointLight, position(point))
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(FOLDER))
    light = actor.get_component_by_class(unreal.PointLightComponent)
    light.set_editor_property('intensity_units', unreal.LightUnits.LUMENS)
    light.set_intensity(22000)
    light.set_attenuation_radius(5600)
    light.set_cast_shadows(False)

start, = [a for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart)]
start.set_actor_location(position((670.4, 47.75, -19.241747139)), False, False)
start.set_actor_rotation(unreal.Rotator(), False)
assert levels.save_current_level()
unreal.log(f'ORION_SHARED_LIFT_REVIEW {len(pieces)} structural pieces and {len(lights)} lights')

unreal.SystemLibrary.quit_editor()
