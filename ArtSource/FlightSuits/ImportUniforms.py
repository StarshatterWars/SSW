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
    if not name.startswith(("SKM_","T_","A_")) and assets.does_asset_exist(dest+'/'+name):return u.load_asset(dest+'/'+name)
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
def insignia():
    master=assets.load_asset(dest+'/M_SSWUniform')
    def patch_tex(suffix):
        tex=run(base/'Insignia'/('Squadron_'+suffix+'.png'),'T_Squadron_'+suffix)
        tex.set_editor_properties(dict(srgb=suffix not in ('N','ORM'),compression_settings=u.TextureCompressionSettings.TC_NORMALMAP if suffix=='N' else u.TextureCompressionSettings.TC_MASKS if suffix=='ORM' else u.TextureCompressionSettings.TC_DEFAULT))
        save(tex)
        return tex
    normal,orm=patch_tex('N'),patch_tex('ORM')
    import runpy
    roll=runpy.run_path(str(base/'SquadronRoll.py'))['roll']
    for _,_,_,unit,_,_ in roll():
        name='Squadron_'+unit
        mi=make('MI_'+name,u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew)
        mat.set_material_instance_parent(mi,master)
        params=[]
        for param,value in [('Fabric',patch_tex(unit)),('Stitch',normal),('Finish',orm)]:
            info=u.MaterialParameterInfo()
            info.set_editor_property('name',param)
            entry=u.TextureParameterValue()
            entry.set_editor_properties(dict(parameter_info=info,parameter_value=value))
            params.append(entry)
        mi.set_editor_property('texture_parameter_values',params)
        mat.update_material_instance(mi)
        save(mi)
        u.log('Squadron fabric '+name)
    tape=make('MI_NameTape',u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew)
    mat.set_material_instance_parent(tape,master)
    tape_params=[]
    for token,suffix in [('Fabric',''),('Stitch','_N'),('Finish','_ORM')]:
        tex=run(base/'Insignia'/('NameTape'+suffix+'.png'),'T_NameTape'+suffix)
        tex.set_editor_properties(dict(srgb=not suffix,compression_settings=u.TextureCompressionSettings.TC_NORMALMAP if suffix=='_N' else u.TextureCompressionSettings.TC_MASKS if suffix else u.TextureCompressionSettings.TC_DEFAULT))
        save(tex)
        info=u.MaterialParameterInfo()
        info.set_editor_property("name",token)
        entry=u.TextureParameterValue()
        entry.set_editor_properties(dict(parameter_info=info,parameter_value=tex))
        tape_params.append(entry)
    tape.set_editor_property("texture_parameter_values",tape_params)
    mat.update_material_instance(tape)
    save(tape)
    for path in sorted((base/'Rig').glob('SKM_*_NameTape.fbx')):
        obj=meshfile(path)
        slots=list(obj.get_editor_property('materials'))
        slots[0].set_editor_property('material_interface',tape)
        obj.set_editor_property('materials',slots)
        save(obj)
    for prefix in ('','Marakan'):
        metal=make('MI_'+prefix+'RankMetal',u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew)
        mat.set_material_instance_parent(metal,master)
        metal_params=[]
        for token,suffix in [('Fabric',''),('Stitch','_N'),('Finish','_ORM')]:
            tex=run(base/'Insignia'/(prefix+'RankMetal'+suffix+'.png'),'T_'+prefix+'RankMetal'+suffix)
            tex.set_editor_properties(dict(srgb=not suffix,compression_settings=u.TextureCompressionSettings.TC_NORMALMAP if suffix=='_N' else u.TextureCompressionSettings.TC_MASKS if suffix else u.TextureCompressionSettings.TC_DEFAULT))
            save(tex)
            info=u.MaterialParameterInfo()
            info.set_editor_property("name",token)
            entry=u.TextureParameterValue()
            entry.set_editor_properties(dict(parameter_info=info,parameter_value=tex))
            metal_params.append(entry)
        metal.set_editor_property("texture_parameter_values",metal_params)
        mat.update_material_instance(metal)
        save(metal)
        for path in sorted([*(base/'Rig').glob('SKM_*_Rank?.fbx'),*(base/'Rig').glob('SKM_*_NamePlate.fbx')]):
            if ('Marakan' in path.stem)!=bool(prefix):continue
            obj=meshfile(path)
            slots=list(obj.get_editor_property('materials'))
            slots[0].set_editor_property('material_interface',metal)
            obj.set_editor_property('materials',slots)
            save(obj)
    for path in sorted((base/'Rig').glob('SKM_*_Squadron.fbx')):
        obj=meshfile(path)
        slots=list(obj.get_editor_property('materials'))
        assert len(slots)==1
        slots[0].set_editor_property('material_interface',assets.load_asset(dest+'/MI_Squadron_Stallions'))
        obj.set_editor_property('materials',slots)
        save(obj)

def bake():
    paths=sorted((base/'PBR').glob('*.png'))
    assert len(paths)==117,len(paths)
    textures={}
    for p in paths:
        tex=run(p,'T_'+p.stem)
        textures[p.stem]=tex
        normal=p.stem.endswith('_N')
        packed=p.stem.endswith('_ORM')
        tex.set_editor_properties(dict(srgb=not (normal or packed),compression_settings=u.TextureCompressionSettings.TC_NORMALMAP if normal else u.TextureCompressionSettings.TC_MASKS if packed else u.TextureCompressionSettings.TC_DEFAULT))
        save(tex)
    master=make('M_SSWUniform',u.Material,u.MaterialFactoryNew)
    mat.delete_all_material_expressions(master)
    for param,key,sampler,y,channels in [('Fabric','Alliance_Pilot_DutyBlue','COLOR',-400,{'RGB':'BASE_COLOR'}),('Stitch','Alliance_Pilot_Work_N','NORMAL',20,{'RGB':'NORMAL'}),('Finish','Alliance_Pilot_Work_ORM','MASKS',430,{'R':'AMBIENT_OCCLUSION','G':'ROUGHNESS','B':'METALLIC'})]:
        sample=mat.create_material_expression(master,u.MaterialExpressionTextureSampleParameter2D,-460,y)
        sample.set_editor_property('parameter_name',param)
        sample.set_editor_property('texture',textures[key])
        sample.set_editor_property('sampler_type',getattr(u.MaterialSamplerType,'SAMPLERTYPE_'+sampler))
        for channel,prop in channels.items():
            assert mat.connect_material_property(sample,channel,getattr(u.MaterialProperty,'MP_'+prop))
    master.set_editor_property('used_with_skeletal_mesh',True)
    mat.recompile_material(master)
    save(master)
    materials={}
    deck=('Director','Handler','Maintenance','Fuel','Safety','PlaneCaptain','Ordnance')
    for name,tex in textures.items():
        if name.endswith(('_N','_ORM')):continue
        mi=make('MI_'+name,u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew)
        mat.set_material_instance_parent(mi,master)
        if name.startswith('Gear'):key=name
        else:
            prefix,role=name.rsplit('_',1)
            key=prefix+'_'+('Deck' if role in deck else 'Dress' if role=='Command' else 'Flight' if role=='Flight' else 'Work')
        params=[]
        for param,value in [('Fabric',tex),('Stitch',textures[key+'_N']),('Finish',textures[key+'_ORM'])]:
            p=u.MaterialParameterInfo()
            p.set_editor_property('name',param)
            tv=u.TextureParameterValue()
            tv.set_editor_properties(dict(parameter_info=p,parameter_value=value))
            params.append(tv)
        mi.set_editor_property('texture_parameter_values',params)
        mat.update_material_instance(mi)
        save(mi)
        materials[name]=mi
    for f in sorted((base/'Rig').glob('SKM*.fbx')):
        if '_Rank' in f.stem or f.stem.endswith(('_Squadron','_NameTape','_NamePlate')):continue
        obj=meshfile(f)
        key=f.stem[4:]
        if key.endswith('_Duty'):key='Alliance_'+key+'Blue'
        if not key.endswith(('Flight','DutyBlue')):key='Gear'+key.split('_')[-1]
        slots=list(obj.get_editor_property('materials'))
        assert len(slots)==1
        slots[0].set_editor_property('material_interface',materials[key])
        obj.set_editor_property('materials',slots)
        assert obj.get_editor_property('materials')[0].get_editor_property('material_interface')==materials[key]
        save(obj)
    u.log('RIG_IMPORT SAVED '+str(len(materials))+' material instances')
def seat(name):
    opts=u.FbxImportUI()
    opts.set_editor_properties(dict(automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_ANIMATION,import_as_skeletal=True,import_mesh=False,import_animations=True,import_materials=False,import_textures=False,create_physics_asset=False,skeleton=sk))
    opts.anim_sequence_import_data.set_editor_properties(dict(import_bone_tracks=True,import_custom_attribute=False,import_meshes_in_bone_hierarchy=False))
    anim=run(base/'Rig'/(name+'.fbx'),name,opts)
    assert anim.get_editor_property('skeleton')==sk
    assert anim.get_play_length()>.9,anim.get_play_length()
    save(anim)
    u.log("RIG_IMPORT seated "+str(anim.get_play_length()))
def helmets():
    orig=u.load_asset('/Game/OrionWardrobe/Equipment/SM_OrionFlightHelmet')
    for path in (base/'Rig').glob('SM_*Helmet.fbx'):
        opt=u.FbxImportUI()
        opt.set_editor_properties(dict(automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH,import_as_skeletal=False,import_mesh=True,import_animations=False,import_materials=False,import_textures=False))
        opt.static_mesh_import_data.set_editor_properties(dict(auto_generate_collision=False,combine_meshes=True))
        helmet=run(path,path.stem,opt)
        assert len(helmet.get_editor_property("static_materials"))==2
        for i in range(2):helmet.set_material(i,orig.get_material(i))
        save(helmet)
        u.log("RIG_IMPORT helmet "+str(helmet.get_bounds()))
helmets()
for clip in sorted((base/'Rig').glob('A_*.fbx')):seat(clip.stem)
bake()
insignia()
