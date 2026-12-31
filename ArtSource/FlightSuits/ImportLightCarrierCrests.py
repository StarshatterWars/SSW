"""Unreal Python commandlet. Import only the CVL group crests and current CV-2 badge."""
import runpy
from pathlib import Path
import unreal as u

base=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))/'ArtSource/FlightSuits'
helpers=runpy.run_path(str(base/'ImportSchoolPatches.py'))
run,make,save,dest=[helpers[key] for key in ('run','make','save','dest')]
mat=u.MaterialEditingLibrary
master=u.load_asset(dest+'/M_SSWUniform')
rows=list(runpy.run_path(str(base/'LightCarrierCrests.py'))['ships']())
sources=[('Carrier_Archon','Alliance_Archon_2.png')]
for row,_ in rows:
    key=('Carrier_' if row[2]=='Carrier' else 'Ship_')+row[1].replace(' ','')
    sources.append((key,row[5]))
assert len(sources)==17
def fabric(mi):
    return next(e.get_editor_property('parameter_value') for e in mi.get_editor_property('texture_parameter_values')
                if str(e.get_editor_property('parameter_info').get_editor_property('name'))=='Fabric')

for key,source in sources:
    tex=run(base/'Insignia/Ships'/source,'T_'+key)
    save(tex)
    mi=make('MI_'+key,u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew)
    mat.set_material_instance_parent(mi,master)
    params=[]
    for param,value in [('Fabric',tex),('Stitch',u.load_asset(dest+'/T_Squadron_N')),('Finish',u.load_asset(dest+'/T_Squadron_ORM'))]:
        assert value,param
        info=u.MaterialParameterInfo()
        info.set_editor_property('name',param)
        entry=u.TextureParameterValue()
        entry.set_editor_properties(dict(parameter_info=info,parameter_value=value))
        params.append(entry)
    mi.set_editor_property('texture_parameter_values',params)
    mat.update_material_instance(mi)
    save(mi)
    assert fabric(mi)==tex
    u.log('SSW_CREST_OK '+key)

for unit in ('Alliance_Kestrels','Alliance_Nightjars','Alliance_BlackKites','Alliance_StarOwls',
             'Marakan_AshTalons','Dantari_EmberDrakes','Marakan_Moonlances','Marakan_NightArrows'):
    key='Squadron_'+unit
    mi=u.load_asset(dest+'/MI_'+key)
    tex=u.load_asset(dest+'/T_'+key)
    assert mi and tex and fabric(mi)==tex,key
    u.log('SSW_AIR_WING_OK '+key)
