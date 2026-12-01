"""Add Orion's dark PBR exterior finish to the dorsal review hull."""
import unreal

root = '/Game/Models/Orion'
folder = root + '/Windows'
name = 'M_OrionHullAztecPBR'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
edit = unreal.MaterialEditingLibrary
material = assets.load_asset(f'{folder}/{name}') if assets.does_asset_exist(f'{folder}/{name}') else None
if not material:
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, folder, unreal.Material, unreal.MaterialFactoryNew())
assert material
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
legacy_windows = custom('Identify the painted bridge windows', output.CMOT_FLOAT1,
                        [('Glow', emissive, 'RGB'), ('BridgeArea', bridge_area, '')], '''
    return BridgeArea * smoothstep(0.012, 0.085, max(Glow.r, max(Glow.g, Glow.b)));
''', -350, 835)
plates = custom('Two staggered scales of low contrast Aztec plating', output.CMOT_FLOAT1,
                [('AtlasUV', uv, '')], '''
    float2 grid = AtlasUV * float2(94.0, 71.0);
    grid.x += fmod(floor(grid.y), 2.0) * 0.5;
    float2 tile = floor(grid);
    float grain = frac(sin(dot(tile, float2(19.17, 37.71))) * 12781.52);
    float zone = frac(sin(dot(floor(tile / float2(4, 3)), float2(13.27, 7.19))) * 6177.57);
    float filter = 1.0 - smoothstep(0.25, 1.0, max(length(ddx(grid)), length(ddy(grid))));
    return lerp(0.5, grain * 0.58 + zone * 0.42, filter);
''', -590, -500)
paint = custom('Preserve the original blue markings and Terrellian insignia', output.CMOT_FLOAT1,
               [('AtlasUV', uv, ''), ('Original', albedo, 'RGB')], '''
    float stripe = smoothstep(0.004, 0.017, Original.b - max(Original.r, Original.g));
    float luma = dot(Original, float3(0.2126, 0.7152, 0.0722));
    float2 logoUV = (AtlasUV - float2(0.471, 0.707)) / float2(0.059, 0.057);
    float logo = (1.0 - smoothstep(0.95, 1.08, length(logoUV))) * smoothstep(0.048, 0.115, luma);
    return max(stripe, logo);
''', -590, -270)
color = custom('Graphite steel and original livery', output.CMOT_FLOAT3,
               [('Original', albedo, 'RGB'), ('Plate', plates, ''), ('Paint', paint, ''),
                ('LegacyWindow', legacy_windows, '')], '''
    float luma = dot(Original, float3(0.2126, 0.7152, 0.0722));
    float3 steel = max(0.012, luma * (0.54 + 0.28 * Plate)) * float3(0.96, 0.99, 1.04);
    float3 finish = lerp(steel, Original * 1.11, Paint);
    return lerp(finish, (0.034 + 0.012 * Plate) * float3(0.96, 0.99, 1.04), LegacyWindow);
''', -240, -330)
roughness = custom('Satin variation and protected paint', output.CMOT_FLOAT1,
                   [('Source', orm, 'G'), ('Plate', plates, ''), ('Paint', paint, '')], '''
    return lerp(clamp(0.33 + (Plate - 0.5) * 0.15 + Source * 0.17, 0.28, 0.61), 0.53, Paint);
''', -240, -10)
metallic = custom('Conductive hull and nonmetallic markings', output.CMOT_FLOAT1,
                  [('Paint', paint, '')], 'return lerp(0.87, 0.07, Paint);', -240, 160)
connect(color, '', property.MP_BASE_COLOR)
connect(roughness, '', property.MP_ROUGHNESS)
connect(metallic, '', property.MP_METALLIC)
connect(orm, 'R', property.MP_AMBIENT_OCCLUSION)
clean_normal = custom('Remove painted-window relief from replaced patches', output.CMOT_FLOAT3,
                      [('Original', normal, 'RGB'), ('LegacyWindow', legacy_windows, '')],
                      'return normalize(lerp(Original, float3(0, 0, 1), LegacyWindow));', -180, 555)
clean_glow = custom('Use interior light behind the real bridge glazing', output.CMOT_FLOAT3,
                    [('Glow', emissive, 'RGB'), ('BridgeArea', bridge_area, '')],
                    'return Glow * (1.0 - BridgeArea);', -180, 710)
connect(clean_normal, '', property.MP_NORMAL)
connect(clean_glow, '', property.MP_EMISSIVE_COLOR)
edit.recompile_material(material)
assert assets.save_loaded_asset(material)
hull = assets.load_asset(f'{folder}/SM_OrionHullThreeLevelBridge')
assert hull
hull.set_material(0, material)
assert assets.save_loaded_asset(hull)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
actor, = [a for a in actors.get_all_level_actors()
          if a.get_actor_label() == 'Orion hull with dorsal and forward windows']
actor.get_component_by_class(unreal.StaticMeshComponent).set_material(0, material)
assert levels.save_current_level()
unreal.log('ORION_HULL_PBR saved graphite Aztec finish on dorsal review hull with the original 4K markings')
