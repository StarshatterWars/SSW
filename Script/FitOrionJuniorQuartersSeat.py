"""Fit the head door and desk-chair interaction on the shared junior room Blueprint."""
from math import atan2, degrees
import unreal

name = 'BP_OrionJuniorOfficerQuarters'
path = f'/Game/Models/Orion/Quarters/{name}'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
blueprint = assets.load_asset(path)
assert blueprint, path
defaults = unreal.get_default_object(blueprint.generated_class())

def find_prop(mesh_name):
    prop, = (entry for entry in defaults.get_editor_property('furnishings')
             if entry.get_editor_property('mesh').get_name() == mesh_name)
    mesh = prop.get_editor_property('mesh')
    transform = prop.get_editor_property('transform')
    return mesh.get_bounds(), transform

bounds, chair = find_prop('SM_Chair_Dinning')
desk_bounds, desk = find_prop('SM_OfficeDesk_V2')
chair_center = chair.transform_location(bounds.origin)
toward_desk = desk.transform_location(desk_bounds.origin) - chair_center
toward_desk.z = 0
toward_desk = toward_desk / toward_desk.length()
# Match the sitting animation's floor-level mesh anchor used at the Ops chairs.
position = chair_center + toward_desk * 30.33
position.z = chair.transform_location(bounds.origin - unreal.Vector(0, 0, bounds.box_extent.z)).z + 2
yaw = degrees(atan2(toward_desk.y, toward_desk.x)) - 90
doors = defaults.get_editor_property('interior_doors')
head, = (door for door in doors if door.get_editor_property('closed_collision_extent').x > 0)
bounds = head.get_editor_property('mesh').get_bounds()
center = head.get_editor_property('leaf').transform_location(bounds.origin)
# The Fenris leaf runs along local Y. Turn it across the doorway before fitting its depth.
scale = unreal.Vector(5 / (2 * bounds.box_extent.x), 150 / (2 * bounds.box_extent.y),
                      210 / (2 * bounds.box_extent.z))
rotation = unreal.Rotator(yaw=90)
oriented = unreal.Transform(rotation=rotation, scale=scale)
head.set_editor_property('leaf', unreal.Transform(
    location=center - oriented.transform_location(bounds.origin), rotation=rotation, scale=scale))
defaults.modify()
defaults.set_editor_property('interior_doors', doors)
defaults.set_editor_property('seat_anchors', [
    unreal.Transform(location=position, rotation=unreal.Rotator(yaw=yaw))])
assert assets.save_loaded_asset(blueprint, False)
unreal.log(f'ORION_JUNIOR_QUARTERS_SEAT_SAVED {position} yaw={yaw}')
