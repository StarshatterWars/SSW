import unreal as u
from pathlib import Path
lib=u.EditorAssetLibrary
edit=u.MaterialEditingLibrary
dst='/Game/ThirdPerson/OrionRecreation'
root=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))/'ArtSource/UI/Pinball'
def load_art(name,ui=False):
    path=dst+'/'+name
    if not lib.does_asset_exist(path):
        job=u.AssetImportTask()
        job.filename=str(root/(name+'.png'))
        job.destination_path=dst
        job.automated=True
        job.save=True
        u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([job])
    tex=lib.load_asset(path)
    assert tex
    if ui:
        tex.set_editor_property('lod_group',u.TextureGroup.TEXTUREGROUP_UI)
        tex.set_editor_property('compression_settings',u.TextureCompressionSettings.TC_EDITOR_ICON)
    else:
        tex.set_editor_property('power_of_two_mode',u.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    assert lib.save_loaded_asset(tex,False)
    return tex
art=load_art('T_QuantumDrive')
base='/Game/PoolArcadeAndBar/'
instance=lib.load_asset(base+'Materials/M_Pinball_Machine_02_Inst')
for param in ('Cabinet Art','Emissive Texture'):
    edit.set_material_instance_texture_parameter_value(instance,param,art)
    u.log('QuantumDrive '+param+' '+str(edit.get_material_instance_texture_parameter_value(instance,param)))
edit.update_material_instance(instance)
assert lib.save_loaded_asset(instance,False)
for param in ('Cabinet Art','Emissive Texture'):
    assert edit.get_material_instance_texture_parameter_value(instance,param)==art
u.log('QuantumDrive installed '+str(instance))
if (root/'T_QuantumDriveBoard.png').exists():
    load_art('T_QuantumDriveBoard',True)
    u.log('QuantumDrive board ready')
