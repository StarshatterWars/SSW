"""Import the Blender airfield without replacing Base1 or its donor materials."""
from pathlib import Path
import unreal as ue
root=Path(ue.Paths.project_dir())
dest="/Game/Assets/Ground/JanekAirbase"
name="SM_JanekFlightLine"
assets=ue.get_editor_subsystem(ue.EditorAssetSubsystem)
tools=ue.AssetToolsHelpers.get_asset_tools()
ue.SystemLibrary.execute_console_command(None,"Interchange.FeatureFlags.Import.FBX 0")
task=ue.AssetImportTask()
task.filename=str(root/'ArtSource/Assets/Airbases/FBX'/f'{name}.fbx')
task.destination_path=dest
task.replace_existing=True
task.automated=True
opt=ue.FbxImportUI()
opt.automated_import_should_detect_type=False
opt.mesh_type_to_import=ue.FBXImportType.FBXIT_STATIC_MESH
opt.import_materials=False
opt.import_textures=False
opt.static_mesh_import_data.combine_meshes=True
opt.static_mesh_import_data.auto_generate_collision=False
opt.static_mesh_import_data.normal_import_method=ue.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
opt.static_mesh_import_data.remove_degenerates=False
task.options=opt
tools.import_asset_tasks([task])
assert task.imported_object_paths
mesh=assets.load_asset(dest+'/'+name)
lib=ue.MaterialEditingLibrary
# Retain the same pavement response, with geometry taking over from procedural paint.
shader=root/'Tools/Art/create_janek_runway_pbr.py'
exec(compile(shader.read_text(encoding='utf8').replace('NAME = "M_JanekRunway_PBR"','NAME = "M_JanekFlightLine_PBR"').replace('base = lerp(base,float3(0.68,0.69,0.66),paint);','paint = 0;'),str(shader),'exec'),{})
materials={'Pavement':assets.load_asset('/Game/Assets/Ground/Airbases/M_JanekFlightLine_PBR')}
for label,rgb in {'PaintBorder':(.012,.014,.016),'WhitePaint':(.94,.95,.91),'TaxiGold':(1.,.68,.012),'EdgeWhite':(6.,6.3,7.),
        'ThresholdGreen':(.03,9.,.45),'EndRed':(10.,.03,.01),'TaxiBlue':(.05,1.4,12.),'CautionAmber':(10.,4.,.02)}.items():
    key='M_Janek_'+label
    mat=assets.load_asset(dest+'/'+key) if assets.does_asset_exist(dest+'/'+key) else tools.create_asset(key,dest,ue.Material,ue.MaterialFactoryNew())
    lib.delete_all_material_expressions(mat)
    m=lib.create_material_expression(mat,ue.MaterialExpressionConstant3Vector,-340,0)
    m.set_editor_property('constant',ue.LinearColor(*rgb,1.))
    if max(rgb)>1:
        mat.set_editor_property('shading_model',ue.MaterialShadingModel.MSM_UNLIT)
        prop=ue.MaterialProperty.MP_EMISSIVE_COLOR
    else:
        prop=ue.MaterialProperty.MP_BASE_COLOR
        for port,value in [(ue.MaterialProperty.MP_ROUGHNESS,.93),(ue.MaterialProperty.MP_SPECULAR,.05)]:
            scalar=lib.create_material_expression(mat,ue.MaterialExpressionConstant,-320,160 if value>.5 else 260)
            scalar.set_editor_property("r",value)
            assert lib.connect_material_property(scalar,"",port)
        if label!="PaintBorder":
            fill=lib.create_material_expression(mat,ue.MaterialExpressionConstant3Vector,-340,420)
            fill.set_editor_property('constant',ue.LinearColor(*(v*.085 for v in rgb),1.))
            assert lib.connect_material_property(fill,'',ue.MaterialProperty.MP_EMISSIVE_COLOR)
    assert lib.connect_material_property(m,'',prop)
    lib.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False)
    materials[label]=mat
slots=[str(x.get_editor_property('material_slot_name')) for x in mesh.static_materials]
ue.log('JanekFlightLine slots '+str(slots)+' bounds '+str(mesh.get_bounding_box()))
assert len(slots)==9 and set(slots)==set(materials)
for i,key in enumerate(slots):
    assert materials[key]
    mesh.set_material(i,materials[key])
assert assets.save_loaded_asset(mesh,False)
ue.log('JanekFlightLine import complete')
