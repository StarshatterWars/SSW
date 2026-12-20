import unreal as u
from pathlib import Path
base=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))/'ArtSource/FlightSuits'
dest='/Game/OrionWardrobe/FlightSuits'
tools=u.AssetToolsHelpers.get_asset_tools()
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
u.SystemLibrary.execute_console_command(world,'Interchange.FeatureFlags.Import.FBX 0')
pilot=u.load_asset('/Game/OrionWardrobe/Assembled/MH_OrionPilot/Body/SKM_MH_OrionPilot_BodyMesh')
sk=pilot.get_editor_property('skeleton')
def run(path,name,options=None):
    if not name.startswith(("SM_","A_")) and assets.does_asset_exist(dest+'/'+name):return u.load_asset(dest+'/'+name)
    task=u.AssetImportTask()
    task.set_editor_properties(dict(filename=str(path),destination_path=dest,destination_name=name,automated=True,replace_existing=True,replace_existing_settings=True,save=False))
    if options:
        task.options=options
        task.factory=u.FbxFactory()
    tools.import_asset_tasks([task])
    found=task.get_objects()
    u.log('RIG_IMPORT '+str([x.get_path_name() for x in found]))
    return next(o for o in found if o.get_name()==name)
def meshfile(path):
    opt=u.FbxImportUI()
    opt.set_editor_properties(dict(automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_SKELETAL_MESH,import_as_skeletal=True,import_mesh=True,import_animations=False,import_materials=False,import_textures=False,create_physics_asset=False,skeleton=sk))
    imp=opt.skeletal_mesh_import_data
    imp.set_editor_properties(dict(import_mesh_lods=False,update_skeleton_reference_pose=False,use_t0_as_ref_pose=False,convert_scene=True,convert_scene_unit=True,import_morph_targets=False,normal_import_method=u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS))
    obj=run(path,path.stem,opt)
    assert obj.get_editor_property('skeleton')==sk
    u.log('RIG_IMPORT '+str(obj.get_bounds()))
    return obj
import json
mat=u.MaterialEditingLibrary
def save(obj):
    assert obj.get_path_name().startswith(dest+'/')
    assert assets.save_loaded_asset(obj,False),obj
def make(name,cls,factory):
    if assets.does_asset_exist(dest+'/'+name):return u.load_asset(dest+'/'+name)
    return tools.create_asset(name,dest,cls,factory())
def solid(name,c,metal,rough,opacity=None):
    m=make('M_'+name,u.Material,u.MaterialFactoryNew)
    mat.delete_all_material_expressions(m)
    def val(prop,v,y):
        isvec=isinstance(v,tuple)
        e=mat.create_material_expression(m,u.MaterialExpressionConstant3Vector if isvec else u.MaterialExpressionConstant,-350,y)
        e.set_editor_property('constant' if isvec else 'r',u.LinearColor(*v,1) if isvec else v)
        assert mat.connect_material_property(e,'',getattr(u.MaterialProperty,'MP_'+prop))
    if opacity:
        m.set_editor_property('blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
        m.set_editor_property('two_sided',True)
        val('OPACITY',opacity,380)
    val('BASE_COLOR',c,-200)
    val('ROUGHNESS',rough,0)
    val('METALLIC',metal,190)
    mat.recompile_material(m)
    save(m)
    return m
mats=[solid('PressureGraphite',(.033,.044,.053),.33,.45),solid('ClearVisor',(.21,.27,.31),.03,.125,.16),solid('BlackSeal',(.009,.012,.015),0.,.84),solid('AllianceHelmetBand',(.075,.153,.246),.38,.42),solid('TitaniumRim',(.26,.28,.295),.78,.32),solid('AllianceHelmetMarker',(.19,.46,.6),.25,.28)]
red=solid('MarakanHelmetBand',(.325,.057,.024),.46,.41)
brass=solid('MarakanHelmetMarker',(.53,.235,.063),.62,.32)
for path in sorted((base/'Rig').glob('SM_*PressureHelmet.fbx')):
    opt=u.FbxImportUI()
    opt.set_editor_properties(dict(automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH,import_as_skeletal=False,import_mesh=True,import_animations=False,import_materials=False,import_textures=False))
    opt.static_mesh_import_data.set_editor_properties(dict(auto_generate_collision=False,combine_meshes=True))
    helmet=run(path,path.stem,opt)
    slots=helmet.get_editor_property('static_materials')
    names=[str(s.get_editor_property('material_slot_name')) for s in slots]
    u.log('RIG_IMPORT slots '+str(names))
    expected=['PressureShell','Faceplate','Seal','Branch','Titanium','Indicator']
    assert set(expected)==set(names)
    for i,n in enumerate(names):helmet.set_material(i,mats[expected.index(n)])
    save(helmet)
    name=path.stem.replace('SM_','SM_Marakan_')
    other=run(path,name,opt)
    for i,n in enumerate(names):other.set_material(i,mats[expected.index(n)])
    other.set_material(names.index('Branch'),red)
    other.set_material(names.index('Indicator'),brass)
    save(other)
