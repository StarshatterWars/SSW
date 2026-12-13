"""Install the aligned, collision-enabled Deck 13 outboard shop slab."""
from pathlib import Path
import sys
import unreal

root=Path(unreal.Paths.project_dir())
sys.path.insert(0,str(root/'Script'))
from ExportOrionLaunchLayout import export_layout

name='Orion_D13_StarboardShopFloor'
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

assert level.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert level.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
for a in actors.get_all_level_actors():
    if a.get_actor_label()=='Deck 13 starboard shop welded floor':
        assert actors.destroy_actor(a)
floor=-2034.1747139
anchor=unreal.Vector(60600,12600,floor-b.box_extent.z)-b.origin
a=actors.spawn_actor_from_class(unreal.StaticMeshActor,anchor)
a.set_actor_label('Deck 13 starboard shop welded floor')
a.set_folder_path(unreal.Name('Orion welded deck floors'))
a.static_mesh_component.set_static_mesh(mesh)
a.static_mesh_component.set_collision_profile_name('BlockAll')
p,e=a.get_actor_bounds(False)
assert abs(p.z+e.z-floor)<.1 and abs(p.y-e.y-10700)<.1
assert abs(p.y+e.y-14500)<.1 and p.x+e.x<71800
assert level.save_current_level()
export_layout(start)
live=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
group,=(g for g in live.get_editor_property('mesh_groups') if g.get_editor_property('mesh')==mesh)
assert group.get_editor_property('walk_collision')
unreal.log('ORION_D13_SHOP_WELDED_FLOOR_BAKED')
unreal.SystemLibrary.quit_editor()
