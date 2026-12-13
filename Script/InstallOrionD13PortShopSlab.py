"""Install the mirrored Deck 13 port shop support slab."""
from pathlib import Path
import sys
import unreal

root=Path(unreal.Paths.project_dir())
sys.path.insert(0,str(root/'Script'))

name='Orion_D13_PortShopFloor'
source=root/'ArtSource/Assets/Orion/Decks'/f'{name}.fbx'
level=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
destination='/Game/Models/Orion/Decks'
task=unreal.AssetImportTask()
options=unreal.FbxImportUI()
options.set_editor_property('automated_import_should_detect_type',False)
options.set_editor_property('mesh_type_to_import',unreal.FBXImportType.FBXIT_STATIC_MESH)
options.set_editor_property('import_materials',False)
options.set_editor_property('import_textures',False)
options.static_mesh_import_data.set_editor_property('auto_generate_collision',False)
for key,value in dict(filename=str(source),destination_path=destination,automated=True,
                      replace_existing=True,save=False,options=options).items():
    task.set_editor_property(key,value)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
path,=task.imported_object_paths
mesh=assets.load_asset(path)
b=mesh.get_bounds()
assert abs(b.box_extent.x-5900)<1 and abs(b.box_extent.y-1900)<1 and abs(b.box_extent.z-16.5)<.2,b

materials={
    'Orion_Gray_Floor_1m':assets.load_asset(destination+'/M_OrionGrayFloor_1m'),
    'Orion_Ceiling_1m':assets.load_asset(destination+'/M_OrionCharcoalCeiling_1m'),
    'Orion_Slab_Edge':assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel'),
}
for i,slot in enumerate(mesh.get_editor_property('static_materials')):
    m=materials[str(slot.get_editor_property('imported_material_slot_name'))]
    assert m
    mesh.set_material(i,m)
mesh.get_editor_property('body_setup').set_editor_property('collision_trace_flag',unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
assert assets.save_loaded_asset(mesh,False)


assert level.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
label='Deck 13 port shop welded floor'
scene=actors.get_all_level_actors()
starboard,=(actor for actor in scene if actor.get_actor_label()=='Deck 13 starboard shop welded floor')
center,extent=starboard.get_actor_bounds(False)
assert abs(center.y-12600)<1 and abs(extent.y-1900)<1
for actor in scene:
    if actor.get_actor_label()==label:
        assert actors.destroy_actor(actor)
anchor=unreal.Vector(center.x,-center.y,center.z)-b.origin
actor=actors.spawn_actor_from_class(unreal.StaticMeshActor,anchor)
actor.set_actor_label(label)
actor.set_folder_path(unreal.Name('Orion welded deck floors'))
actor.static_mesh_component.set_static_mesh(mesh)
actor.static_mesh_component.set_collision_profile_name('BlockAll')
port_center,port_extent=actor.get_actor_bounds(False)
assert abs(port_center.y+center.y)<.1 and (port_extent-extent).length()<1

live=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
groups=live.get_editor_property('mesh_groups')
reference,=(group for group in groups if group.get_editor_property('mesh').get_name()=='Orion_D13_StarboardShopFloor')
reference_transform,=reference.get_editor_property('transforms')
rotation=reference_transform.rotation.rotator()
assert max(abs(rotation.pitch),abs(rotation.yaw),abs(rotation.roll))<.05,rotation
assert (reference_transform.scale3d-unreal.Vector(1,1,1)).length()<.001
position=reference_transform.translation
starboard_center=position+reference.get_editor_property('mesh').get_bounds().origin
assert abs(starboard_center.y-12600)<1.0,starboard_center
reflected=unreal.Vector(starboard_center.x,-starboard_center.y,starboard_center.z)-b.origin
port=unreal.OrionLaunchMeshGroup()
port.set_editor_property('mesh',mesh)
port.set_editor_property('walk_collision',True)
port.set_editor_property('transforms',[unreal.Transform(location=reflected)])
installed=[group for group in groups if group.get_editor_property('mesh')!=mesh]
live.set_editor_property('mesh_groups',installed+[port])
assert level.save_current_level()
assert assets.save_loaded_asset(live,False)
unreal.log('ORION_D13_PORT_SUPPORT_INSTALLED_AND_COLLIDABLE')
unreal.SystemLibrary.quit_editor()
