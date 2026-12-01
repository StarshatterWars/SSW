"""Project the original Orion hull insignia onto prominent interior bulkheads."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion Terrellian bulkhead insignia'
DEST = '/Game/ThirdPerson/OrionWayfinding'
NAME = 'M_OrionTerrellianBulkheadDecal'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
edit = unreal.MaterialEditingLibrary
assert levels.load_level(MAP)
path = f'{DEST}/{NAME}'
material = assets.load_asset(path) if assets.does_asset_exist(path) else None
if not material:
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        NAME, DEST, unreal.Material, unreal.MaterialFactoryNew())

edit.delete_all_material_expressions(material)
material.set_editor_property('blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
material.set_editor_property('material_domain',unreal.MaterialDomain.MD_DEFERRED_DECAL)
uv = edit.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate,-620,0)
atlas = edit.create_material_expression(material,unreal.MaterialExpressionTextureObject,-620,150)
atlas.set_editor_property('texture',assets.load_asset('/Game/Models/Orion/Hull_4K'))
mask = edit.create_material_expression(material,unreal.MaterialExpressionCustom,-340,0)
mask.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
inputs = []
for name in ('UV','Atlas'):
    param = unreal.CustomInput()
    param.set_editor_property('input_name',name)
    inputs.append(param)
mask.set_editor_property('inputs',inputs)
assert edit.connect_material_expressions(uv,'',mask,'UV')
assert edit.connect_material_expressions(atlas,'',mask,'Atlas')
mask.set_editor_property('code',"""
    float2 p = UV * 2.0 - 1.0;
    float2 atlasUV = float2(0.471, 0.707) + p * float2(0.061, 0.058);
    float3 source = Texture2DSample(Atlas, AtlasSampler, atlasUV).rgb;
    float luma = dot(source, float3(0.2126, 0.7152, 0.0722));
    float shape = smoothstep(0.055, 0.175, luma);
    return shape * (1.0 - smoothstep(0.91, 1.01, length(p)));
""")
paint = edit.create_material_expression(material,unreal.MaterialExpressionConstant3Vector,-330,220)
paint.set_editor_property('constant',unreal.LinearColor(.66,.76,.81,1))
assert edit.connect_material_property(paint,'',unreal.MaterialProperty.MP_BASE_COLOR)
assert edit.connect_material_property(mask,'',unreal.MaterialProperty.MP_OPACITY)
edit.recompile_material(material)
assert assets.save_loaded_asset(material)

for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)

# Projection volumes are shallow so the insignia stays on the selected wall.
locations = (
    ('Bridge approach end bulkhead',13190,0,16802,0,330),
    ('Bridge lift landing',12114,212,-53,180,263),
    ('Deck 11 connector',50400,292,-55,90,258),
    ('Ops mezzanine crew approach',63020,288,-53,90,254),
    ('Port recreation junction',62396,-16600,2000,0,260),
    ('Starboard recreation junction',62396,16600,2000,0,260),
)
for label,x,y,z,yaw,size in locations:
    actor = actors.spawn_actor_from_class(unreal.DecalActor,unreal.Vector(x,y,z),unreal.Rotator(yaw=yaw))
    assert actor,label
    actor.set_actor_label('Terrellian insignia / ' + label)
    actor.set_folder_path(unreal.Name(FOLDER))
    decal = actor.get_component_by_class(unreal.DecalComponent)
    decal.set_editor_property('decal_size',unreal.Vector(12,size*.5,size*.5))
    decal.set_decal_material(material)

assert levels.save_current_level()
unreal.log(f'ORION_TERRELLIAN_INSIGNIA decals={len(locations)}')
