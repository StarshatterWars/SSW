"""Install the four cut deck slabs in the runtime Orion layout only."""
from pathlib import Path
import unreal as u
root=Path(u.Paths.project_dir())
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
groups=list(layout.get_editor_property('mesh_groups'))
assert any(str(t.get_editor_property('panel_id'))=='DIR-D10-ENG' for t in layout.get_editor_property('terminals'))
dest='/Game/Models/Orion/Decks'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
for base in ('Orion_D10_Floor_EngineeringSpine','SM_OrionDeck11Welded','SM_OrionD12HullExtension','SM_OrionD13HullExtension'):
    name=base+'_MainEngineering'
    source=assets.load_asset(dest+'/'+base)
    group,=[g for g in groups if g.get_editor_property('mesh') and g.get_editor_property('mesh').get_name() in (base,name)]
    assert group.get_editor_property('walk_collision')
    opt=u.FbxImportUI()
    opt.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_textures=False,import_materials=False,automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH))
    opt.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=False))
    task=u.AssetImportTask()
    task.set_editor_properties(dict(filename=str(root/'ArtSource/Assets/Orion/Decks'/(name+'.fbx')),destination_path=dest,destination_name=name,options=opt,automated=True,save=False,replace_existing=True,replace_existing_settings=True))
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh=assets.load_asset(dest+'/'+name)
    assert mesh and mesh!=source
    a,b=source.get_bounds(),mesh.get_bounds()
    u.log('ENG slab '+name+' '+str(a)+' '+str(b))
    assert (a.origin-b.origin).length()<.5 and (a.box_extent-b.box_extent).length()<.5
    def slots(m):return [str(s.get_editor_property('imported_material_slot_name')) for s in m.get_editor_property('static_materials')]
    u.log('ENG slots '+str(slots(source))+' '+str(slots(mesh)))
    assert len(slots(mesh))==len(slots(source))==3
    for i,slot in enumerate(slots(mesh)):
        material=source.get_material(slots(source).index(slot))
        assert material
        mesh.set_material(i,material)
    mesh.get_editor_property('body_setup').set_editor_property('collision_trace_flag',u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    assert assets.save_loaded_asset(mesh,False)
    group.set_editor_property('mesh',mesh)
layout.set_editor_property('mesh_groups',groups)
assert assets.save_loaded_asset(layout,False)
u.log('ENG slabs installed')
