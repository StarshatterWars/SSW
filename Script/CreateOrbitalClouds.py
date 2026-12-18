"""Build the SSW orbital weather shell material in Unreal Editor."""
import unreal as u
from pathlib import Path
folder=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))/'ArtSource/Planets'
for source in [folder/'janek_lights.png', *sorted(folder.glob('ssw_*_sites.png'))]:
    task = u.AssetImportTask()
    task.set_editor_property('filename', str(source))
    task.set_editor_property('destination_path','/Game/GameData/Galaxy/PlanetMaterials')
    for key in ['automated','save','replace_existing']:
        task.set_editor_property(key,True)
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    assert u.EditorAssetLibrary.does_asset_exist('/Game/GameData/Galaxy/PlanetMaterials/'+source.stem)
mask = u.load_asset('/Game/GameData/Galaxy/PlanetMaterials/janek_lights')
assert mask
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
lights=node(u.MaterialExpressionTextureSampleParameter2D,-300,410,parameter_name='LightsTexture',texture=mask)
assert lib.connect_material_expressions(uv,'',lights,'UVs')
enable=node(u.MaterialExpressionScalarParameter,-300,670,parameter_name='SettlementLights',default_value=0.)
layer=custom("""
float day = smoothstep(-0.08,0.45,dot(normalize(N),normalize(SunDir.xyz)));
float3 cloud = lerp(float3(.006,.009,.017),float3(.92,.96,1.),day);
float night = 1.-smoothstep(-.19,.015,dot(normalize(N),normalize(SunDir.xyz)));
float lamps = saturate(Mask.r*Enabled*night*2.2);
float alpha = Cover.r + (1.-Cover.r)*lamps;
float3 emission = cloud*Cover.r + (1.-Cover.r)*lamps*float3(3.,1.45,.48);
return float4(emission/max(alpha,.0001),alpha);
""",u.CustomMaterialOutputType.CMOT_FLOAT4,140,N=normal,SunDir=sun,Cover=tex,Mask=lights,Enabled=enable)
for prop, rgb in [(u.MaterialProperty.MP_OPACITY,False),(u.MaterialProperty.MP_EMISSIVE_COLOR,True)]:
    channels=node(u.MaterialExpressionComponentMask,0,0 if rgb else 240,r=rgb,g=rgb,b=rgb,a=not rgb)
    assert lib.connect_material_expressions(layer,'',channels,'')
    assert lib.connect_material_property(channels,'',prop)
lib.recompile_material(m)
assert u.EditorAssetLibrary.save_loaded_asset(m,False)
u.log('Orbital weather material saved')
