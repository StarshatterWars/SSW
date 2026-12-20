"""Run after phalanx_slide.py in SSW Editor with -run=pythonscript."""
from pathlib import Path
import unreal as u
root=Path(u.Paths.project_dir())
dst='/Game/Models/Weapons/Turret/PhalanxCannon'
lib=u.EditorAssetLibrary
tools=u.AssetToolsHelpers.get_asset_tools()
u.SystemLibrary.execute_console_command(None,'Interchange.FeatureFlags.Import.FBX 0')
name='M_PhalanxSteel'
mat=u.load_asset(dst+'/'+name) if lib.does_asset_exist(dst+'/'+name) else tools.create_asset(name,dst,u.Material,u.MaterialFactoryNew())
mel=u.MaterialEditingLibrary
mel.delete_all_material_expressions(mat)
v=mel.create_material_expression(mat,u.MaterialExpressionVertexColor,-400,0)
assert mel.connect_material_property(v,'',u.MaterialProperty.MP_BASE_COLOR)
for y,val,key in [(180,.52,u.MaterialProperty.MP_METALLIC),(300,.38,u.MaterialProperty.MP_ROUGHNESS)]:
    c=mel.create_material_expression(mat,u.MaterialExpressionConstant,-400,y)
    c.set_editor_property('r',val)
    assert mel.connect_material_property(c,'',key)
mel.recompile_material(mat)
lib.save_loaded_asset(mat)
for name in ['SM_PhalanxHousing','SM_PhalanxSlide']:
    opt=u.FbxImportUI()
    opt.import_as_skeletal=False
    opt.import_materials=False
    opt.import_textures=False
    opt.automated_import_should_detect_type=False
    opt.mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH
    data=opt.static_mesh_import_data
    data.combine_meshes=True
    data.auto_generate_collision=False
    data.generate_lightmap_u_vs=False
    data.vertex_color_import_option=u.VertexColorImportOption.REPLACE
    task=u.AssetImportTask()
    task.destination_path=dst
    task.destination_name=name
    task.filename=str(root/'ArtSource/Assets/Turret/FBX'/(name+'.fbx'))
    task.automated=True
    task.replace_existing=True
    task.options=opt
    task.factory=u.FbxFactory()
    tools.import_asset_tasks([task])
    mesh=u.load_asset(dst+'/'+name)
    mesh.set_material(0,mat)
    bounds=mesh.get_bounds()
    u.log('[SlideCheck] '+name+' '+str(bounds.origin)+' '+str(bounds.box_extent))
    if name.endswith('Slide'):
        assert abs(bounds.origin.x+bounds.box_extent.x-128.009)<.05
    lib.save_loaded_asset(mesh,False)
