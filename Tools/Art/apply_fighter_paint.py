"""Run after apply_fleet_hull_finish.py. Preserve the stock finish until a pilot paints the fighter."""
from pathlib import Path
import unreal as u

root=Path(u.Paths.project_dir())
art=root/"ArtSource/Generated/ShipPBR/Fleet/FighterPaint"
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
edit=u.MaterialEditingLibrary
P=u.MaterialProperty
label="Pilot two-tone metallic finish v1"
def node(mat,kind,x,y):
    return edit.create_material_expression(mat,kind,x,y)
def load(path):
    obj=assets.load_asset(path)
    assert obj,path
    return obj
def mask(ship):
    folder=f"/Game/Models/{ship}/Finish"
    if ship in ("Viper","Cobra"):
        key=f"T_{ship}PaintLayer"
        path=folder+"/"+key
        if not assets.does_asset_exist(path):
            t=u.AssetImportTask()
            t.filename=str(art/(key+".png"))
            t.automated=True
            t.destination_path=folder
            t.save=True
            u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([t])
        return load(path)
    return load(folder+("/T_Falcon_BlueMarkings_BC" if ship=="Falcon" else f"/T_{ship}_AlloyAndPaintMask"))
def vector(mat,name,index):
    n=node(mat,u.MaterialExpressionVectorParameter,1300,400+index*30)
    for k,v in dict(parameter_name=name,group="Livery",default_value=u.LinearColor(0.,0.,0.,0.),use_custom_primitive_data=True,primitive_data_index=index).items():
        n.set_editor_property(k,v)
    return n
def apply(path,ship=None):
    mat=load(path)
    assert isinstance(mat,u.Material),path
    base=edit.get_material_property_input_node(mat,P.MP_BASE_COLOR)
    assert base,path
    if isinstance(base,u.MaterialExpressionCustom) and base.get_editor_property("description")==label:
        u.log("FIGHTER_FINISH already applied "+path)
        return
    primary=vector(mat,"PilotHull",16)
    secondary=vector(mat,"PilotMarkings",20)
    feeds={"ActivePaint":(primary,"A"),"HullTint":(primary,"RGB"),"PanelTint":(secondary,"RGB")}
    if ship:
        sample=node(mat,u.MaterialExpressionTextureSample,1300,1350)
        sample.set_editor_property("texture",mask(ship))
        sample.set_editor_property("sampler_type",u.MaterialSamplerType.SAMPLERTYPE_COLOR)
        feeds["PanelMask"]=(sample,"A")
    def wrap(prop,title,code,kind,y):
        original=edit.get_material_property_input_node(mat,prop)
        if not original:
            return
        pin=edit.get_material_property_input_node_output_name(mat,prop)
        inputs={"Stock":(original,pin),**feeds}
        n=node(mat,u.MaterialExpressionCustom,1900,y)
        n.set_editor_property("description",title)
        n.set_editor_property("code",code)
        n.set_editor_property("output_type",kind)
        pins=[]
        for k in inputs:
            item=u.CustomInput()
            item.set_editor_property("input_name",k)
            pins.append(item)
        n.set_editor_property("inputs",pins)
        for k,(other,out) in inputs.items():
            assert edit.connect_material_expressions(other,out,n,k),(path,k,out)
        assert edit.connect_material_property(n,"",prop)
    zone="smoothstep(.24,.67,PanelMask)" if ship else "1.0"
    body=f"""float coat = {zone};
float shade = dot(Stock, float3(.2126,.7152,.0722));
float3 tint = lerp(HullTint, PanelTint, coat);
return lerp(Stock, tint * clamp(.52 + 1.8 * shade,.52,1.0), saturate(ActivePaint));"""
    wrap(P.MP_BASE_COLOR,label,body,u.CustomMaterialOutputType.CMOT_FLOAT3,-300)
    if ship:
        for prop,name,a,b,y in [(P.MP_METALLIC,"Metallic",.68,.56,50),(P.MP_ROUGHNESS,"Roughness",.41,.42,340)]:
            wrap(prop,label+" "+name,f"return lerp(Stock,lerp({a},{b},{zone}),saturate(ActivePaint));",u.CustomMaterialOutputType.CMOT_FLOAT1,y)
    edit.layout_material_expressions(mat)
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False),path
    u.log("FIGHTER_FINISH applied "+path)
for ship,key in [("Falcon","Finish/M_FalconLayeredGunmetal"),("Falcon","Finish/M_FalconLayeredHull"),("Falcon","Finish/M_FalconLayeredCondition"),("Eagle","Eagle_D"),("Stormhawk","Hull"),("Thunderbolt","M_Thunderbolt"),("Zodiac","Main"),("Viper","M_Viper"),("Cobra","M_Cobra")]:
    apply(f"/Game/Models/{ship}/{key}",ship)
# Badges retain faction colours even on custom trim.
import runpy
runpy.run_path(str(root/"Tools/Art/refresh_fleet_badges.py"))
u.log("FIGHTER_FINISH complete")
