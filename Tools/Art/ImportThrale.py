"""Import the full-colour Thrale district. One ISM section and no per-window lights."""
import unreal as u
from pathlib import Path
root=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
folder='/Game/Assets/Ground/Thrale'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
tools=u.AssetToolsHelpers.get_asset_tools()
u.SystemLibrary.execute_console_command(None,"Interchange.FeatureFlags.Import.FBX 0")
task=u.AssetImportTask()
task.filename=str(root/'ArtSource/Assets/Thrale/SM_ThralePort.fbx')
task.destination_path=folder
task.replace_existing=True
task.automated=True
opt=u.FbxImportUI()
opt.import_materials=False
opt.import_textures=False
data=opt.static_mesh_import_data
data.auto_generate_collision=False
data.combine_meshes=True
data.generate_lightmap_u_vs=False
data.vertex_color_import_option=u.VertexColorImportOption.REPLACE
task.options=opt
tools.import_asset_tasks([task])
assert task.imported_object_paths
mesh=assets.load_asset(folder+'/SM_ThralePort')
e=mesh.get_bounds().box_extent
u.log('Thrale bounds '+str(e))
assert 940<e.x<1150 and 940<e.y<1150 and 100<e.z<200
assert len(mesh.static_materials)==1
mat=assets.load_asset(folder+'/M_ThralePort') if assets.does_asset_exist(folder+'/M_ThralePort') else tools.create_asset('M_ThralePort',folder,u.Material,u.MaterialFactoryNew())
m=u.MaterialEditingLibrary
m.delete_all_material_expressions(mat)
mat.set_editor_property('used_with_instanced_static_meshes',True)
def node(kind,x,y):
    return m.create_material_expression(mat,kind,x,y)
uv=node(u.MaterialExpressionTextureCoordinate,-1080,0)
color=node(u.MaterialExpressionVertexColor,-1080,300)
def output(prop,y,code,scalar=False):
    n=node(u.MaterialExpressionCustom,-590,y)
    n.set_editor_property('output_type',u.CustomMaterialOutputType.CMOT_FLOAT1 if scalar else u.CustomMaterialOutputType.CMOT_FLOAT3)
    pins=[]
    for key in ('Tile','Tint','Finish'):
        p=u.CustomInput()
        p.set_editor_property('input_name', key)
        pins.append(p)
    n.set_editor_property('inputs',pins)
    n.set_editor_property('code',"""
float glass=1-step(.05,abs(Finish-.125));
float metal=1-step(.05,abs(Finish-.375));
float lamp=1-step(.05,abs(Finish-.5));
float2 f=abs(frac(Tile)-.5);
float2 aa=max(fwidth(Tile),.0001);
float2 edge=smoothstep(.46-aa,.48+aa,f);
float panel=1-max(edge.x,edge.y);
float seed=frac(52.982*frac(dot(floor(Tile),float2(.06711,.00584))));
float fade=1-saturate(max(aa.x,aa.y)*1.6);
""" + code)
    for a,b,c in [(uv,'','Tile'),(color,'','Tint'),(color,'A','Finish')]:
        assert m.connect_material_expressions(a,b,n,c)
    assert m.connect_material_property(n,'',prop)
P=u.MaterialProperty
output(P.MP_BASE_COLOR,-350,"return Tint.rgb*(1+fade*(seed*.18-.09-(1-panel)*(.15+.52*glass)));")
output(P.MP_ROUGHNESS,0,"return .72-.5*glass-.33*metal-.22*lamp;",True)
output(P.MP_METALLIC,220,"return .72*metal+.18*glass;",True)
output(P.MP_EMISSIVE_COLOR,440,"return Tint.rgb*lamp*1.7+glass*lerp(.035,step(.79,seed)*panel,fade)*lerp(float3(.18,.44,.67),float3(.8,.49,.24),step(.90,seed));")
m.recompile_material(mat)
mesh.set_material(0,mat)
assert assets.save_loaded_asset(mat,False) and assets.save_loaded_asset(mesh,False)
u.log("Thrale import complete")
