import unreal as u
from pathlib import Path
base=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))/'ArtSource/FlightSuits'
dest='/Game/OrionWardrobe/FlightSuits'
tools=u.AssetToolsHelpers.get_asset_tools()
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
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
    normal,orm=[assets.load_asset(dest+'/T_Squadron_'+key) for key in ('N','ORM')]
    import runpy
    roll=runpy.run_path(str(base/'SquadronRoll.py'))['roll']
    for _,_,_,unit,_,_ in roll():
        if unit not in {'Alliance_BlackKites','Alliance_Kestrels','Alliance_Nightjars','Alliance_StarOwls','Dantari_EmberDrakes','Marakan_AshTalons','Marakan_Moonlances','Marakan_NightArrows'}:continue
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
if __name__=="__main__":
    insignia()
