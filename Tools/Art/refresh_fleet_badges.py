"""Rebuild masked fleet badges without tinting their artwork with fighter paint."""
import unreal as u

edit = u.MaterialEditingLibrary
assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
folder = "/Game/Models/FleetFinish/Insignia/"
prop = u.MaterialProperty

# Reserve a margin for a dark outer keyline around the original artwork.
# Sample in uniform control flow so mip gradients stay valid in distant views.
shader = """
float2 p = (UV - 0.5) * 1.10 + 0.5;
float4 ink = Texture2DSample(Badge, BadgeSampler, p);
float2 d = float2(RIM_WIDTH, 0);
float rim = max(max(Texture2DSample(Badge, BadgeSampler, p+d.xy).a,
                    Texture2DSample(Badge, BadgeSampler, p-d.xy).a),
                max(Texture2DSample(Badge, BadgeSampler, p+d.yx).a,
                    Texture2DSample(Badge, BadgeSampler, p-d.yx).a));
float cover = max(ink.a, rim);
"""
paint = """
float3 rgb = saturate(ink.rgb / max(ink.a, 0.4));
float3 key = float3(0.009, 0.014, 0.025);
float3 color = lerp(key, rgb, smoothstep(0.12,0.55,ink.a));
return float4(color, cover);
"""
roundel = """
// Paint only the stars, the ring and their narrow outline. Leave all gaps clear.
float3 edge = float3(0.006, 0.012, 0.024);
return float4(lerp(edge, float3(1,1,1), smoothstep(0.12,0.48,ink.a)), cover);
"""

def build(faction, texture):
    path = folder + "M_Fleet" + faction + "Insignia"
    mat = assets.load_asset(path)
    logo = assets.load_asset(folder + texture)
    assert mat and logo and mat.get_editor_property("blend_mode") == u.BlendMode.BLEND_MASKED, path
    alliance = faction == "Terellian"
    edit.delete_all_material_expressions(mat)
    if alliance:
        # Keep the white roundel and narrow edge legible beside bright engine lights.
        mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
        mat.set_editor_property("two_sided", True)

    def node(kind,x,y,**settings):
        obj = edit.create_material_expression(mat,kind,x,y)
        for key,value in settings.items():
            obj.set_editor_property(key,value)
        return obj

    def link(source,target,pin):
        assert edit.connect_material_expressions(source,"",target,pin),pin

    def output(source,slot):
        assert edit.connect_material_property(source,"",slot),slot

    tex = node(u.MaterialExpressionTextureObject,-1100,0,texture=logo)
    uv = node(u.MaterialExpressionTextureCoordinate,-1100,260)
    inputs = []
    for name in ("Badge","UV"):
        pin = u.CustomInput()
        pin.set_editor_property("input_name",name)
        inputs.append(pin)
    code = shader.replace("RIM_WIDTH", "0.016" if alliance else "0.032") + (roundel if alliance else paint)
    sample = node(u.MaterialExpressionCustom,-850,0,description="Fleet insignia with contrast keyline",
                  code=code,inputs=inputs,output_type=u.CustomMaterialOutputType.CMOT_FLOAT4)
    link(tex,sample,"Badge")
    link(uv,sample,"UV")
    rgb = node(u.MaterialExpressionComponentMask,-600,0,r=True,g=True,b=True,a=False)
    alpha = node(u.MaterialExpressionComponentMask,-600,260,r=False,g=False,b=False,a=True)
    link(sample,rgb,"")
    link(sample,alpha,"")
    if not alliance:
        output(rgb,prop.MP_BASE_COLOR)
    output(alpha,prop.MP_OPACITY_MASK)
    # Keep the printed design readable in shadow without illuminating the hull.
    fill = node(u.MaterialExpressionMultiply,-360,100,const_b=0.54 if alliance else 0.14)
    link(rgb,fill,"A")
    output(fill,prop.MP_EMISSIVE_COLOR)
    if not alliance:
        output(node(u.MaterialExpressionConstant,-350,360,r=0.83),prop.MP_ROUGHNESS)
        output(node(u.MaterialExpressionConstant,-350,460,r=0.10),prop.MP_SPECULAR)
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False),path
    u.log("FLEET_BADGE_OK "+path)

for faction,texture in (("Terellian","T_Falcon_InsigniaLarge"),("Marakan","T_MarakanLogo"),("Dantari","T_DantariLogo")):
    if globals().get("ONLY_FACTION", faction) == faction:
        build(faction,texture)
