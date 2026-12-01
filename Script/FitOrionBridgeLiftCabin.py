"""Fit the Orion Living Quarters cabin mesh in the Orion bridge and accommodation lifts."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Script'))
from ExportOrionLaunchLayout import export_layout

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene=actors.get_all_level_actors()
lifts = [a for a in scene if isinstance(a, unreal.OrionIslandElevator) and
         (a.get_actor_label() == 'Bridge mezzanine personnel lift'
          or str(a.get_folder_path()) == 'Orion accommodations lifts')]
assert len(lifts) == 3
folder = 'Orion lift cabin finish'
for actor in scene:
    if str(actor.get_folder_path()) in (folder, 'Orion bridge lift cabin finish'):
        assert actors.destroy_actor(actor)

pack='/Game/SciFiOrionMarsLivingQuarters/Meshes/ElevatorMeshes/'
keep=unreal.AttachmentRule.KEEP_WORLD

def finish(lift, name, mesh_name, local_center, scale):
    platform = lift.get_editor_property('platform')
    frame = lift.get_actor_transform()
    mesh=assets.load_asset(pack+mesh_name)
    assert mesh,mesh_name
    bounds=mesh.get_bounds()
    # The cabin asset opens along +Y. Rotate that opening toward the landing.
    yaw=lift.get_actor_rotation().yaw-90
    v=bounds.origin
    offset=unreal.MathLibrary.rotate_angle_axis(
        unreal.Vector(v.x*scale.x,v.y*scale.y,v.z*scale.z),yaw,unreal.Vector(0,0,1))
    center=frame.transform_location(local_center)
    actor=actors.spawn_actor_from_class(unreal.StaticMeshActor,center-offset,unreal.Rotator(yaw=yaw))
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(folder))
    actor.set_actor_scale3d(scale)
    component=actor.static_mesh_component
    component.set_static_mesh(mesh)
    component.set_mobility(unreal.ComponentMobility.MOVABLE)
    component.set_collision_profile_name('NoCollision')
    actor.attach_to_component(platform,'',keep,keep,keep,False)
    assert actor.get_attach_parent_actor()==lift
    actual,extent=actor.get_actor_bounds(False)
    assert abs(actual.z-center.z)<.1
    assert extent.x<201 and extent.y<172,(name,extent)

for lift in lifts:
    name = lift.get_actor_label()
    scale = unreal.Vector(.875, 1.2, .94)
    finish(lift, name + ' / Living Quarters cabin shell', 'SM_ElevatorInnerV02',
           unreal.Vector(-1, 0, 139), scale)
    finish(lift, name + ' / Living Quarters handrails', 'SM_ElevatorInnerHandRails',
           unreal.Vector(0, 0, 141), scale)

assert levels.save_current_level()
export_layout(start,include_review_signs=True)
unreal.log('ORION_PACK_LIFT_CABINS_BAKED count=3')
