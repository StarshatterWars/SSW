"""Install deck edge welds on the runtime carrier, retaining the independent hull."""
from pathlib import Path
import unreal as u
root=Path(u.Paths.project_dir())
deck=next((n for n in (12,13) if f'-D{n}' in u.SystemLibrary.get_command_line().split()),0)
name=f'SM_OrionD{deck}HullExtension' if deck else 'SM_OrionDeckEdgeWelds'
dest='/Game/Models/Orion/Decks'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
get=lambda a,k:a.get_editor_property(k)
apply='-FitSeams' in u.SystemLibrary.get_command_line().split()
if apply:
    opt=u.FbxImportUI()
    opt.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_textures=False,import_materials=False,automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH))
    opt.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=False))
    task=u.AssetImportTask()
    task.set_editor_properties(dict(filename=str(root/'ArtSource/Assets/Orion/Decks'/(name+'.fbx')),destination_path=dest,destination_name=name,options=opt,automated=True,save=False,replace_existing=True,replace_existing_settings=True))
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
mesh=assets.load_asset(dest+'/'+name)
assert mesh
b=mesh.get_bounds()
if deck:
    assert abs(b.box_extent.z-16.5)<.05 and abs(b.origin.z+b.box_extent.z-(-654.1747 if deck==12 else -2034.1747))<.05
    assert b.box_extent.x>90000
else:assert b.box_extent.z>12000
groups=list(get(layout,'mesh_groups'))
if apply:
    get(mesh,'body_setup').set_editor_property('collision_trace_flag',u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    steel=u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
    mats=[steel]
    if deck:
        slots={'Floor':assets.load_asset(dest+'/M_OrionGrayFloor_1m'),'Ceiling':assets.load_asset(dest+'/M_OrionCharcoalCeiling_1m'),'Edge':steel}
        mats=[slots[str(get(slot,'imported_material_slot_name'))] for slot in get(mesh,'static_materials')]
        assert len(mats)==3 and all(mats)
    for i,m in enumerate(mats):mesh.set_material(i,m)
    assert assets.save_loaded_asset(mesh,False)
    groups=[g for g in groups if get(g,'mesh')!=mesh]
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=mesh,materials=mats,walk_collision=True,chase_row=-1,transforms=[u.Transform()]))
    groups.append(g)
    layout.set_editor_property('mesh_groups',groups)
    assert assets.save_loaded_asset(layout,False)
g,=[g for g in groups if get(g,'mesh')==mesh]
assert get(g,'walk_collision') and get(get(mesh,'body_setup'),'collision_trace_flag')==u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
u.log('HEAD_CHECK welds '+str(mesh.get_bounds()))
