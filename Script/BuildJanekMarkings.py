"""Build the Janek-only Alliance markings. Run from Unreal with -run=pythonscript."""
from pathlib import Path
import unreal as u

root = Path(u.Paths.project_dir())
dest = '/Game/Assets/Ground/JanekAirbase/'
fleet = '/Game/Models/FleetFinish/Insignia/'
station = '/Game/CITY_PACK/INTERIORS/GENERATOR_ROOM/'
assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
edit = u.MaterialEditingLibrary


def local_copy(source, name):
    path = dest + name
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    return assets.duplicate_asset(source, path)


def instance_ready(material):
    if not material.get_editor_property('used_with_instanced_static_meshes'):
        material.set_editor_property('used_with_instanced_static_meshes', True)
        assert assets.save_loaded_asset(material, False)


# Restore the missing concrete section permutation for packaged tower instances.
instance_ready(assets.load_asset('/Game/SciFiMegaBundle/SciFiEnvrionment/Materials/MasterMaterials/M_Concrete_Simple_A'))
seal = local_copy(fleet+'M_FleetTerellianInsignia', 'M_JanekAllianceMark')
instance_ready(seal)
u.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.FBX 0")
task = u.AssetImportTask()
task.filename = str(root/'ArtSource/Assets/Airbases/FBX/SM_JanekAllianceMark.fbx')
task.destination_path = dest.rstrip('/')
task.automated = True
task.replace_existing = True
options = u.FbxImportUI()
options.automated_import_should_detect_type = False
options.mesh_type_to_import = u.FBXImportType.FBXIT_STATIC_MESH
options.import_materials = False
options.import_textures = False
options.static_mesh_import_data.auto_generate_collision = False
options.static_mesh_import_data.combine_meshes = True
task.options = options
u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
assert task.imported_object_paths
mark = assets.load_asset(dest+'SM_JanekAllianceMark')
mark.set_material(0,seal)
assert assets.save_loaded_asset(mark,False)
box = mark.get_bounding_box()
u.log('JANEK_MARK '+str(box.min)+' '+str(box.max))
assert abs(box.max.x-box.min.x-100)<.1

# Keep the animated donor graph, PBR maps and warning paint. Only change the two
# navy logo islands of the generator atlas. Both marks face the service aisle.
mat = local_copy(station+'MATERIALS/M_GENERATOR_LIGHT','M_JanekGenerator')
prop = u.MaterialProperty.MP_BASE_COLOR
source = edit.get_material_property_input_node(mat,prop)
assert source
if not isinstance(source,u.MaterialExpressionCustom):
    logo = edit.create_material_expression(mat,u.MaterialExpressionTextureObject,-880,-480)
    logo.set_editor_property('texture',assets.load_asset(fleet+'T_Falcon_InsigniaLarge'))
    uv = edit.create_material_expression(mat,u.MaterialExpressionTextureCoordinate,-880,-670)
    stamp = edit.create_material_expression(mat,u.MaterialExpressionCustom,-330,-330)
    stamp.set_editor_property('output_type',u.CustomMaterialOutputType.CMOT_FLOAT3)
    pins=[]
    links={'Original':source,'Logo':logo,'AtlasUV':uv}
    for name in links:
        pin=u.CustomInput()
        pin.set_editor_property('input_name',name)
        pins.append(pin)
    stamp.set_editor_property('inputs',pins)
    stamp.set_editor_property('code',"""
float2 p = AtlasUV * 640.0;
float2 delta = p - float2(p.x < 258.0 ? 241.5 : 271.5, 456.5);
float2 localUV = delta / float2(26.0,26.0) + 0.5;
float4 seal = Texture2DSample(Logo, LogoSampler, saturate(localUV));
float3 navy = float3(0.005,0.008,0.021);
float3 replacement = lerp(navy,seal.rgb,seal.a * (all(abs(delta) < 13.0) ? 1.0 : 0.0));
float region = all(abs(p - float2(255.5,456.5)) < float2(30.5,24.0)) ? 1.0 : 0.0;
return lerp(Original.rgb, replacement, region);
""")
    for name,node in links.items():
        assert edit.connect_material_expressions(node,'',stamp,name)
    assert edit.connect_material_property(stamp,'',prop)
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False)
instance_ready(mat)
generator = local_copy(station+'MESHES/SM_GENERATOR_2','SM_JanekGenerator')
generator.set_material(0,mat)
assert assets.save_loaded_asset(generator,False)
u.log("JANEK_OK")
