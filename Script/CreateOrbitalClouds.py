"""Build the SSW orbital weather shell material in Unreal Editor."""
import unreal as u
lib = u.MaterialEditingLibrary
path = '/Game/Game/M_OrbitalWeather'
m = u.load_asset(path) if u.EditorAssetLibrary.does_asset_exist(path) else u.AssetToolsHelpers.get_asset_tools().create_asset(
    'M_OrbitalWeather', '/Game/Game', u.Material, u.MaterialFactoryNew())
assert m
lib.delete_all_material_expressions(m)
m.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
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
phase = node(u.MaterialExpressionScalarParameter,-1100,-300,parameter_name='Turns')
uv = custom('return float2(0.5 + atan2(N.x,-N.y)*0.1591549431 - Spin, acos(clamp(N.z,-1.0,1.0))*0.3183098862);',
            u.CustomMaterialOutputType.CMOT_FLOAT2,-300,N=normal,Spin=phase)
tex = node(u.MaterialExpressionTextureSampleParameter2D,-260,-300,parameter_name='WeatherMap',
           texture=u.load_asset('/Engine/EngineResources/WhiteSquareTexture'))
assert lib.connect_material_expressions(uv,'',tex,'UVs')
color = custom('float day = smoothstep(-0.08,0.45,dot(normalize(N),normalize(SunDir.xyz))); return lerp(float3(0.006,0.009,0.017),float3(0.92,0.96,1.0),day);',
               u.CustomMaterialOutputType.CMOT_FLOAT3,140,N=normal,SunDir=sun)
assert lib.connect_material_property(tex,'R',u.MaterialProperty.MP_OPACITY)
assert lib.connect_material_property(color,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
lib.recompile_material(m)
assert u.EditorAssetLibrary.save_loaded_asset(m,False)
u.log('Orbital weather material saved')
