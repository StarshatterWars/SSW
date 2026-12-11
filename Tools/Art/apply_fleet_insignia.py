"""Import measured insignia meshes, and bind the existing faction artwork."""
import json
import os
from pathlib import Path
import runpy
import unreal as u

root = Path(u.Paths.project_dir())
review = root/"Saved/FleetHullFinish"
art = root/"ArtSource/Generated/ShipPBR/Fleet"
dest = "/Game/Models/FleetFinish"
assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
tools = u.AssetToolsHelpers.get_asset_tools()
edit = u.MaterialEditingLibrary

os.environ["SSW_FLEET_DECALS_ONLY"]="1"
os.environ["SSW_FLEET_DEFER_QUIT"]="1"
runpy.run_path(str(root/"Tools/Art/apply_fleet_hull_finish.py"))

def save(asset):
    assert assets.save_loaded_asset(asset,False),asset.get_path_name()

def load(path):
    return assets.load_asset(path) if assets.does_asset_exist(path) else None

def load_import(path,folder,options=None):
    task=u.AssetImportTask()
    task.filename=str(path)
    task.destination_path=folder
    task.automated=True
    task.replace_existing=True
    if options:
        task.options=options
    tools.import_asset_tasks([task])
    result=load(folder+"/"+path.stem)
    assert result, str(path)
    return result

palette = {}
for empire, path in {
        "Terellian":art/"Falcon/T_Falcon_InsigniaLarge.png",
        "Marakan":root/"ArtSource/UI/Factions/T_MarakanLogo.png",
        "Dantari":root/"ArtSource/UI/Factions/T_DantariLogo.png"}.items():
    folder=dest+"/Insignia"
    tex=load(folder+"/"+path.stem) or load_import(path,folder)
    tex.set_editor_property("compression_settings",u.TextureCompressionSettings.TC_BC7)
    tex.set_editor_property("mip_gen_settings",u.TextureMipGenSettings.TMGS_SHARPEN2)
    tex.set_editor_property("address_x",u.TextureAddress.TA_CLAMP)
    tex.set_editor_property("address_y",u.TextureAddress.TA_CLAMP)
    save(tex)
    name=f"M_Fleet{empire}Insignia"
    mat=load(folder+"/"+name)
    if not mat:
        mat=tools.create_asset(name,folder,u.Material,u.MaterialFactoryNew())
        mat.set_editor_property("blend_mode",u.BlendMode.BLEND_MASKED)
        mat.set_editor_property("opacity_mask_clip_value",.4)
        sample=edit.create_material_expression(mat,u.MaterialExpressionTextureSample,-220,0)
        sample.set_editor_property("texture",tex)
        assert edit.connect_material_property(sample,"RGB",u.MaterialProperty.MP_BASE_COLOR)
        assert edit.connect_material_property(sample,"A",u.MaterialProperty.MP_OPACITY_MASK)
        for prop,value in ((u.MaterialProperty.MP_ROUGHNESS,.69),(u.MaterialProperty.MP_SPECULAR,.17)):
            scalar=edit.create_material_expression(mat,u.MaterialExpressionConstant,-250,200)
            scalar.set_editor_property("r",value)
            assert edit.connect_material_property(scalar,"",prop)
        edit.recompile_material(mat)
        save(mat)
    palette[empire]=mat

opts=u.FbxImportUI()
opts.set_editor_property("automated_import_should_detect_type",False)
opts.set_editor_property("mesh_type_to_import",u.FBXImportType.FBXIT_STATIC_MESH)
opts.import_materials=False
opts.import_textures=False
opts.static_mesh_import_data.auto_generate_collision=False
u.SystemLibrary.execute_console_command(None,"Interchange.FeatureFlags.Import.FBX 0")

audit=json.loads((review/"audit.json").read_text())
fits=json.loads((review/"emblem-fit.json").read_text())
for name,count in fits.items():
    if not count:
        continue
    mesh=load_import(art/"Insignia"/f"SM_{name}_FactionInsignia.fbx",dest+"/Insignia",opts)
    mesh.set_material(0,palette[audit[name]["faction"]])
    save(mesh)

window_count=0
windows=json.loads((review/"Review/window-fit.json").read_text())
for name, info in windows.items():
    if info["status"]!="fitted":
        continue
    mesh=load_import(art/"Windows"/f"SM_{name}_ExteriorWindows.fbx",dest+"/Windows",opts)
    for i, slot in enumerate(mesh.get_editor_property("static_materials")):
        glass=str(slot.get_editor_property("imported_material_slot_name"))=="FleetWindowGlass"
        material=load(dest+("/M_"+audit[name]["faction"]+"BacklitGlass" if glass else "/M_FleetGlazingFrame"))
        assert material,name
        mesh.set_material(i,material)
    save(mesh)
    window_count+=1

u.log(f"FLEET_EMBLEMS_IMPORTED {sum(bool(n) for n in fits.values())} ships, {sum(fits.values())} patches, {window_count} glazing meshes")
u.SystemLibrary.quit_editor()
