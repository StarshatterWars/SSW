"""Build the CV6 satin titanium hull and preserve matte interior faces."""
import unreal

root = '/Game/Models/Orion'
folder = root + '/Windows'
name = 'M_OrionTitanium'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
edit = unreal.MaterialEditingLibrary
material = assets.load_asset(f'{folder}/{name}') if assets.does_asset_exist(f'{folder}/{name}') else None
if not material:
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, folder, unreal.Material, unreal.MaterialFactoryNew())
assert material
material.set_editor_property('two_sided',True)
edit.delete_all_material_expressions(material)


def node(cls, x, y):
    return edit.create_material_expression(material, cls, x, y)


def texture(name, kind, y):
    expression = node(unreal.MaterialExpressionTextureSample, -880, y)
    image = assets.load_asset(f'{root}/{name}')
    assert image, name
    expression.set_editor_property('texture', image)
    expression.set_editor_property('sampler_type', kind)
    return expression


def custom(title, output_type, inputs, code, x, y):
    expression = node(unreal.MaterialExpressionCustom, x, y)
    expression.set_editor_property('description', title)
    expression.set_editor_property('output_type', output_type)
    properties = []
    for name, source, pin in inputs:
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', name)
        properties.append(entry)
    expression.set_editor_property('inputs', properties)
    for name, source, pin in inputs:
        assert edit.connect_material_expressions(source, pin, expression, name)
    expression.set_editor_property('code', code)
    return expression


def connect(expression, pin, channel):
    assert edit.connect_material_property(expression, pin, channel)


sampler = unreal.MaterialSamplerType
property = unreal.MaterialProperty
output = unreal.CustomMaterialOutputType
albedo = texture('Hull_4K', sampler.SAMPLERTYPE_COLOR, -300)
normal = texture('Hull_B_SSW_Normal', sampler.SAMPLERTYPE_NORMAL, 390)
orm = texture('Hull_SSW_ORM', sampler.SAMPLERTYPE_MASKS, 90)
emissive = texture('Hull_G_4K', sampler.SAMPLERTYPE_COLOR, 680)
uv = node(unreal.MaterialExpressionTextureCoordinate, -880, -490)
local = node(unreal.MaterialExpressionPreSkinnedPosition, -880, 900)
local_interpolator = node(unreal.MaterialExpressionVertexInterpolator, -740, 900)
assert edit.connect_material_expressions(local, '', local_interpolator, '')
bridge_area = custom('Forward bridge skin only', output.CMOT_FLOAT1,
                     [('HullPosition', local_interpolator, '')], '''
    float3 p = HullPosition * 0.01;
    return smoothstep(-24.0, -20.0, p.x) * (1.0 - smoothstep(123.0, 134.0, p.x))
        * smoothstep(18.0, 22.0, abs(p.y)) * (1.0 - smoothstep(43.0, 48.0, abs(p.y)))
        * smoothstep(136.0, 139.0, p.z) * (1.0 - smoothstep(182.0, 185.0, p.z));
''', -590, 875)

# Four distinct 96x8 marks. The same atlas rectangles are reused on both sides.
mask = custom('Replaced bridge and dorsal window paint',output.CMOT_FLOAT1,
              [('Bridge',bridge_area,''),('UV',uv,''),('LocalCM',local_interpolator,'')],'''
    float2 px=UV*4096.0;
    float3 pos=LocalCM*.01;
    float band=1-smoothstep(5.,8.,abs(px.y-372.));
    float col=clamp(round((px.x-862.)/160.),0.,3.);
    float stripe=band*(1-smoothstep(49.,53.,abs(px.x-862.-160.*col)));
    float spine=(1-smoothstep(3.,6.,abs(pos.z-172.)))*(1-smoothstep(3.,6.,abs(abs(pos.y)-17.25)));
    float aft=(1-smoothstep(8.,14.,abs(pos.x+1020.)))*(1-smoothstep(5.,9.,abs(pos.z-53.)));
    return max(Bridge,stripe*max(spine,aft));
''',-360,1020)
legacy_windows=custom('Retire old illuminated paint only',output.CMOT_FLOAT1,
                      [('Glow',emissive,'RGB'),('Mask',mask,'')],'''
    return Mask*smoothstep(.012,.085,max(Glow.r,max(Glow.g,Glow.b)));
''',-140,790)
detail=custom('Staggered plating, gasketed inspection covers and fasteners',output.CMOT_FLOAT3,
              [('UV',uv,'')],'''
    float2 grid=UV*float2(92.,116.);
    float footprint=max(length(ddx(grid)),length(ddy(grid)));
    float fade=1.-smoothstep(.035,.13,footprint);
    float fine=1.-smoothstep(.008,.04,footprint);
    grid.x+=.5*fmod(floor(grid.y),2.);
    float2 cell=floor(grid);
    float3 h=frac(cell.xyx*float3(.1031,.1030,.0973));
    h+=dot(h,h.yzx+33.33);
    float2 seed=frac((h.xx+h.yz)*h.zy);
    float2 p=frac(grid)-.5;
    float2 edge=.5-abs(p);
    float2 axis=edge.x<edge.y?float2(sign(p.x),0):float2(0,sign(p.y));
    float dist=min(edge.x,edge.y);
    float aa=max(.001,footprint*.62);
    float seam=1.-smoothstep(.002,.006+aa,dist);
    float lip=1.-smoothstep(.001,.004+aa,abs(dist-.010));
    float2 slope=axis*(lip-seam)*.085;
    float tone=(seed.x-.5)*.075-.21*seam+.045*lip;
    float hatch=step(.875,seed.y);
    float2 q=abs(p)-float2(.106,.143);
    float2 corner=max(q,0.);
    float sd=length(corner)+min(max(q.x,q.y),0.)-.026;
    float rim=1.-smoothstep(.003,.009+aa,abs(sd));
    float2 grad=sign(p)*(corner/max(.001,length(corner)));
    grad+=sign(p)*step(max(q.x,q.y),0.)*(q.x>q.y?float2(1,0):float2(0,1));
    float bolt=1.-smoothstep(.006,.010+aa,length(abs(p)-float2(.100,.138)));
    float latch=1.-smoothstep(.001,.006+aa,max(abs(p.x-.083)-.011,abs(p.y)-.037));
    tone+=hatch*(-.30*rim-.052*(1.-smoothstep(-aa,aa,sd))+fine*(.24*bolt-.31*latch));
    slope+=hatch*.14*grad*sign(sd)*rim;
    return float3(tone,slope)*fade;
''',-575,-490)
paint = custom('Preserve the original blue markings and Terrellian insignia', output.CMOT_FLOAT1,
               [('AtlasUV', uv, ''), ('Original', albedo, 'RGB')], '''
    float stripe = smoothstep(0.004, 0.017, Original.b - max(Original.r, Original.g));
    float luma = dot(Original, float3(0.2126, 0.7152, 0.0722));
    float2 logoUV = (AtlasUV - float2(0.471, 0.707)) / float2(0.059, 0.057);
    float logo = (1.0 - smoothstep(0.95, 1.08, length(logoUV))) * smoothstep(0.048, 0.115, luma);
    return max(stripe, logo);
''', -590, -270)
side=node(unreal.MaterialExpressionTwoSidedSign,-450,1150)
rgb=output.CMOT_FLOAT3
scalar=output.CMOT_FLOAT1
color=custom('Satin titanium beneath blue fleet paint',rgb,[('Base',albedo,'RGB'),('Paint',paint,''),('Old',legacy_windows,''),('Detail',detail,''),('Side',side,'')],'''
    float luma=dot(Base,float3(.2126,.7152,.0722));
    float3 titanium=float3(.93,.975,1.)*clamp(.225+.40*luma,.23,.54);
    float blue=smoothstep(.005,.028,Base.b-max(Base.r,Base.g));
    float3 coat=lerp(titanium,lerp(Base*1.12,Base*.82+float3(.009,.052,.17),blue),Paint);
    coat=lerp(coat,float3(.27,.285,.30),Old);
    return Side<0 ? float3(.125,.135,.145) : saturate(coat*(1.+Detail.x*(1.-Paint*.60)));
''',260,-360)
rough=custom('Brushed finish with satin paint',scalar,[('Source',orm,'G'),('Paint',paint,''),('Detail',detail,''),('Side',side,'')],'''
    return Side<0 ? .86 : lerp(clamp(.32+.19*Source-.36*Detail.x,.32,.62),.53,Paint);
''',260,-80)
metal=custom('Titanium and paint conductivity',scalar,[('Paint',paint,''),('Side',side,'')],
             'return Side<0 ? .08 : lerp(.78,.06,Paint);',260,110)
relief=custom('Subtle inset plate relief',rgb,[('Source',normal,'RGB'),('Old',legacy_windows,''),('Detail',detail,''),('Side',side,'')],'''
    float3 n=lerp(float3(0,0,1),Source,.38*(1.-Old));
    return Side<0 ? float3(0,0,1) : normalize(n+float3(Detail.yz,0.));
''',260,360)
glow=custom('Retain exterior running lights',rgb,[('Glow',emissive,'RGB'),('Mask',mask,''),('Side',side,'')],
            'return Side<0 ? float3(0,0,0) : Glow*(1.-Mask);',260,640)
for expr,channel in [(color,property.MP_BASE_COLOR),(rough,property.MP_ROUGHNESS),(metal,property.MP_METALLIC),(relief,property.MP_NORMAL),(glow,property.MP_EMISSIVE_COLOR)]:
    connect(expr,'',channel)
connect(orm,'R',property.MP_AMBIENT_OCCLUSION)
edit.set_material_usage(material,unreal.MaterialUsage.MATUSAGE_NANITE)
edit.set_material_usage(material,unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
edit.recompile_material(material)
if globals().get('INSTALL',False):
    layout=assets.load_asset(root+'/LaunchBay/DA_OrionLaunchBay')
    groups=list(layout.get_editor_property('mesh_groups'))
    hull,=[g for g in groups if g.get_editor_property('mesh') and g.get_editor_property('mesh').get_name() in ('OrionHullTwoDorsalWindows','OrionHullCommandWindows')]
    slots=list(hull.get_editor_property('materials'))
    assert slots[0].get_name() in ('M_OrionHullAztecMatteInterior','M_OrionTitanium')
    slots[0]=material
    hull.set_editor_property('materials',slots)
    assert assets.save_loaded_asset(material,False)
    layout.set_editor_property('mesh_groups',groups)
    assert assets.save_loaded_asset(layout,False)
    unreal.log('Titanium installed on OrionHullTwoDorsalWindows')
