"""Build the Janek editor time-lapse surface material in Unreal Editor."""
import unreal as u
lib = u.MaterialEditingLibrary
path = '/Game/Developers/SSW/M_JanekSolarPreview'
m = u.load_asset(path) if u.EditorAssetLibrary.does_asset_exist(path) else u.AssetToolsHelpers.get_asset_tools().create_asset(
    'M_JanekSolarPreview', '/Game/Developers/SSW', u.Material, u.MaterialFactoryNew())
assert m
lib.delete_all_material_expressions(m)
m.set_editor_property('blend_mode', u.BlendMode.BLEND_OPAQUE)
m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
m.set_editor_property('two_sided', False)

def node(cls, x, y, **props):
    n = lib.create_material_expression(m, cls, x, y)
    for k, v in props.items():
        n.set_editor_property(k, v)
    return n

def custom(code, typ, y, **inputs):
    pins = []
    for name in inputs:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', name)
        pins.append(pin)
    n = node(u.MaterialExpressionCustom,-620,y,inputs=pins,code=code,output_type=typ)
    for name, source in inputs.items():
        assert lib.connect_material_expressions(source,'',n,name)
    return n

normal = node(u.MaterialExpressionPixelNormalWS,-1100,0)
sun = node(u.MaterialExpressionVectorParameter,-1100,200,parameter_name='ToStar',default_value=u.LinearColor(1,0,0,1))
tex = node(u.MaterialExpressionTextureSampleParameter2D,-1120,-280,parameter_name='BaseTexture',
           texture=u.load_asset('/Game/GameData/Galaxy/PlanetMaterials/janek'))
eye = node(u.MaterialExpressionCameraVectorWS,-1100,410)
color = custom("""
float mu = dot(normalize(N),normalize(SunDir.xyz));
float rim = pow(1-saturate(dot(normalize(N),normalize(Eye))),3);
float day = smoothstep(-0.075,0.12,mu);
float3 direct = pow(max(Albedo.rgb,0.0),1.22) * (0.25+0.76*saturate(mu));
float3 night = float3(.001,.003,.009)+Albedo.rgb*float3(.008,.016,.038);
float3 scattering = rim*float3(.045,.16,.32)*(.18+.82*day);
float3 dusk = float3(.12,.042,.009)*exp(-abs(mu)*24)*(.25+.75*rim);
return lerp(night,direct,day) + scattering + dusk;
""",u.CustomMaterialOutputType.CMOT_FLOAT3,100,N=normal,SunDir=sun,Albedo=tex,Eye=eye)
assert lib.connect_material_property(color,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
lib.recompile_material(m)
assert u.EditorAssetLibrary.save_loaded_asset(m,False)
u.log('Janek solar preview saved')
