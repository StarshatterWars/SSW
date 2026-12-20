"""Run in the SSW editor after exporting TugHandler.py."""
from pathlib import Path
import unreal as u
folder='/Game/Models/Orion/Tow'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
u.SystemLibrary.execute_console_command(world,'Interchange.FeatureFlags.Import.FBX 0')
task=u.AssetImportTask()
options=u.FbxImportUI()
options.set_editor_properties(dict(automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH,import_as_skeletal=False,import_materials=False,import_textures=False))
options.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=False,convert_scene=True,convert_scene_unit=True,force_front_x_axis=False))
task.set_editor_properties(dict(filename=str(Path(__file__).with_name("TugHandler.fbx")),destination_path=folder,destination_name="TugHandler",automated=True,replace_existing=True,save=False))
task.options=options
task.factory=u.FbxFactory()
u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
mesh=next(x for x in task.get_objects() if isinstance(x,u.StaticMesh))
materials={'PressureShell':'M_PressureGraphite','Faceplate':'M_ClearVisor','Seal':'M_BlackSeal','Branch':'M_AllianceHelmetBand','Titanium':'M_TitaniumRim','Indicator':'M_AllianceHelmetMarker'}
slots=mesh.get_editor_property('static_materials')
u.log('TUG slots '+str([str(s.material_slot_name) for s in slots]))
for i,s in enumerate(slots):
    key=str(s.material_slot_name).replace('.','_')
    faces={'DriverSkin':'MI_Face_Skin_Baked_LOD3','DriverTeeth':'MI_Teeth_Baked','DriverEyeL':'MI_EyeL_Baked','DriverEyeR':'MI_EyeR_Baked'}
    if key in ('DeckHandler','BlackLiner','HandlerBoots'):
        colour='Blue' if key=='DeckHandler' else 'Black'
        mat=u.load_asset('/Game/OrionWardrobe/Equipment/M_OrionFlightArmor'+colour)
    elif key in faces:
        mat=u.load_asset('/Game/OrionWardrobe/Assembled/MH_OrionPilot/Face/Materials/'+faces[key])
    else:
        mat=u.load_asset('/Game/OrionWardrobe/FlightSuits/'+materials[key])
    assert mat
    mesh.set_material(i,mat)
box=mesh.get_bounds()
u.log('TUG bounds '+str(box.origin)+' '+str(box.box_extent))
assert -290<box.origin.x<-235 and 60<abs(box.origin.y)<90 and 120<box.origin.z<145
assert len(slots)==13 and all(mesh.get_material(i) for i in range(13))
assert assets.save_loaded_asset(mesh,False)
u.log('TUG HANDLER PASS')
