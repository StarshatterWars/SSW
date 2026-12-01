"""Convert the imported officer wardrobe leaves to native event-driven doors."""
import re
import unreal

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
folder='Orion interactive officer doors'
fenris='/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_'
leaf_mesh=assets.load_asset(fenris)
dark=assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionOfficerCabinSlate')
assert leaf_mesh and dark

def install_cabinet(source):
    mesh=source.static_mesh_component.get_editor_property('static_mesh')
    center,extent=source.get_actor_bounds(False)
    pivot=center+unreal.Vector(extent.x if extent.x>extent.y else 0,
                              extent.y if extent.x<=extent.y else 0,0)
    door=actors.spawn_actor_from_class(unreal.OrionCabinetDoorActor,pivot,unreal.Rotator())
    door.set_actor_label(source.get_actor_label()+' / native hinge')
    door.set_folder_path(unreal.Name(folder))
    component=door.get_editor_property('leaf')
    component.set_static_mesh(mesh)
    closed=source.get_actor_transform()
    component.set_relative_transform(unreal.MathLibrary.make_relative_transform(closed,door.get_actor_transform()),
                                    False,True)
    assert actors.destroy_actor(source)

for apartment in (False,True):
    name='OrionOfficerApartment' if apartment else 'OrionCentralCoreReview'
    assert levels.load_level('/Game/ThirdPerson/Maps/'+name)
    scene=actors.get_all_level_actors()
    existing=[a for a in scene if isinstance(a,unreal.OrionCabinetDoorActor)]
    count=len(existing)
    for actor in scene:
        if not isinstance(actor,unreal.StaticMeshActor):
            continue
        label=actor.get_actor_label()
        if (label=='Wardrobe door' if apartment else re.fullmatch(
                r'Deck (?:10|11|12) / Cabin \d+ / ClosetDoor',label)):
            install_cabinet(actor)
            count+=1
        elif apartment and label=='Apartment deck panel':
            actor.static_mesh_component.set_material(0,dark)
    if apartment and not any(a.get_actor_label()=='Apartment native toilet door' for a in scene):
        door=actors.spawn_actor_from_class(unreal.PersonnelSlidingDoor,unreal.Vector(1028,31,105),
                                          unreal.Rotator(yaw=180))
        door.set_actor_label('Apartment native toilet door')
        door.set_folder_path(unreal.Name(folder))
        door.set_actor_scale3d(unreal.Vector(150/174.,.64,1))
        component=door.get_editor_property('leaf_mesh')
        component.set_static_mesh(leaf_mesh)
        b=leaf_mesh.get_bounds()
        scale=unreal.Vector(87/max(b.box_extent.x,1),10/max(b.box_extent.y,1),105/max(b.box_extent.z,1))
        component.set_relative_scale3d(scale)
        component.set_relative_location(unreal.Vector(-b.origin.x*scale.x,-b.origin.y*scale.y,-b.origin.z*scale.z),
                                        False,True)
    assert count==(1 if apartment else 72),(name,count)
    assert levels.save_current_level()
    unreal.log(f'ORION_NATIVE_CABINET_DOORS map={name} count={count}')
