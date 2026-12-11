"""Apply the fleet hull PBR pass in Unreal using a live hull/material audit."""
import json
import os
import struct
from pathlib import Path
import unreal as u

root = Path(u.Paths.project_dir())
review = root / "Saved/FleetHullFinish"
audit = json.loads((review / "audit.json").read_text(encoding="utf-8"))
fittings = json.loads((review / "Review/window-fit.json").read_text(encoding="utf-8"))
source = root / "ArtSource/Generated/ShipPBR/Fleet"
dest = "/Game/Models/FleetFinish"
assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
tools = u.AssetToolsHelpers.get_asset_tools()
edit = u.MaterialEditingLibrary
p = u.MaterialProperty

def save(asset):
    assert assets.save_loaded_asset(asset, False), asset.get_path_name()

def load(path):
    return assets.load_asset(path) if assets.does_asset_exist(path) else None

def import_asset(path, folder, options=None):
    task = u.AssetImportTask()
    task.filename = str(path)
    task.destination_path = folder
    task.automated = True
    task.replace_existing = True
    if options:
        task.options = options
    tools.import_asset_tasks([task])
    asset = load(folder + "/" + path.stem)
    assert asset, path
    return asset

def make_node(material, cls, x, y):
    return edit.create_material_expression(material, cls, x, y)

def connect(source, pin, node, target):
    assert edit.connect_material_expressions(source, pin, node, target), target

def output(material, source, pin, prop):
    assert edit.connect_material_property(source, pin, prop), str(prop)

def scalar(material, value, x, y):
    expr = make_node(material, u.MaterialExpressionConstant, x, y)
    expr.set_editor_property("r", value)
    return expr, ""

def custom(material, label, body, kind, feeds, x, y):
    expr = make_node(material, u.MaterialExpressionCustom, x, y)
    expr.set_editor_property("description", label)
    expr.set_editor_property("code", body)
    expr.set_editor_property("output_type", kind)
    pins = []
    for name in feeds:
        entry = u.CustomInput()
        entry.set_editor_property("input_name", name)
        pins.append(entry)
    expr.set_editor_property("inputs", pins)
    for name, (node, pin) in feeds.items():
        connect(node, pin, expr, name)
    return expr, ""

def current(material, prop):
    return (edit.get_material_property_input_node(material, prop),
            edit.get_material_property_input_node_output_name(material, prop))

def constant_color(material, rgb, prop, y):
    expr = make_node(material, u.MaterialExpressionConstant3Vector, -250, y)
    expr.set_editor_property("constant", u.LinearColor(*rgb, 1.))
    output(material, expr, "", prop)

decal_only = os.environ.get("SSW_FLEET_DECALS_ONLY") == "1"
if not decal_only:
    normal_path = source / "T_FleetMachining_N.png"
    machining = load(dest + "/" + normal_path.stem) or import_asset(normal_path, dest)
    machining.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_NORMALMAP)
    machining.set_editor_property("srgb", False)
    machining.set_editor_property("lod_bias", 0)
    assert struct.unpack(">II",normal_path.read_bytes()[16:24]) == (4096,4096)
    machining.set_editor_property("max_texture_size", 4096)
    save(machining)

seen = set()
report_path = review/"applied.json"
report = json.loads(report_path.read_text(encoding="utf-8")) if decal_only else {"materials":{}, "glazing":{}, "skipped":{}}
finish_label = "Fleet PBR - separated hull metal and markings"
for ship, record in (() if decal_only else audit.items()):
    if ship in {"Orion", "Falcon"}:
        continue
    for row in record.get("bindings", []):
        path = row["material"]
        if not path or path in seen:
            continue
        seen.add(path)
        material = load(path)
        if not isinstance(material, u.Material):
            report["skipped"][path] = "material is an instance or missing"
            continue
        base, pin = current(material, p.MP_BASE_COLOR)
        if any(token in (row["slot"]+path).lower() for token in ("glass","glazing","canopy","window")):
            emissive, _ = current(material, p.MP_EMISSIVE_COLOR)
            if not emissive:
                constant_color(material,(.065,.125,.17),p.MP_EMISSIVE_COLOR,350)
                edit.recompile_material(material)
                save(material)
            report["glazing"][path] = "authored pane with emission"
            continue
        if not base:
            report["skipped"][path] = "unconnected base color"
            continue
        if isinstance(base, u.MaterialExpressionCustom) and base.get_editor_property("description") == finish_label:
            report["materials"][path] = "already layered"
            continue

        # The legacy artwork supplies markings and low-frequency hull panel tone.
        # The paint mask drives color, metallic response and roughness together.
        art = (base, pin)
        mask = custom(material, "Livery coverage",
                      """float maximum = max(Artwork.r, max(Artwork.g, Artwork.b));
float minimum = min(Artwork.r, min(Artwork.g, Artwork.b));
float chroma = (maximum - minimum) / max(maximum, .045);
return smoothstep(.17, .49, chroma) * smoothstep(.045, .14, maximum);""",
                      u.CustomMaterialOutputType.CMOT_FLOAT1, {"Artwork":art}, 100, 110)
        color = custom(material, finish_label,
                       """float value = dot(Artwork, float3(.2126, .7152, .0722));
float shading = clamp(value * 1.08 + .19, .20, 1.0);
float3 bareMetal = shading * float3(.39, .435, .49);
return lerp(bareMetal, Artwork * .90, Mask);""",
                       u.CustomMaterialOutputType.CMOT_FLOAT3, {"Artwork":art,"Mask":mask}, 430, -150)
        output(material, *color, p.MP_BASE_COLOR)
        metallic = custom(material, "Bare metal to painted markings", "return lerp(.78,.11,Mask);",
                          u.CustomMaterialOutputType.CMOT_FLOAT1, {"Mask":mask}, 430, 90)
        output(material, *metallic, p.MP_METALLIC)

        previous_rough = current(material,p.MP_ROUGHNESS)
        if not previous_rough[0]:
            previous_rough = scalar(material,.48,100,280)
        roughness = custom(material, "Satin alloy and paint roughness",
                           "return lerp(clamp(Original * .26 + .33, .34, .58), .55, Mask);",
                           u.CustomMaterialOutputType.CMOT_FLOAT1,
                           {"Original":previous_rough,"Mask":mask},430,240)
        output(material, *roughness, p.MP_ROUGHNESS)

        sample = make_node(material, u.MaterialExpressionTextureSample, 180, 520)
        sample.set_editor_property("texture", machining)
        sample.set_editor_property("sampler_type", u.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        uv = make_node(material, u.MaterialExpressionTextureCoordinate, -100, 560)
        uv.set_editor_property("u_tiling", 2.)
        uv.set_editor_property("v_tiling", 2.)
        connect(uv, "", sample, "UVs")
        old_normal = current(material, p.MP_NORMAL)
        detail = (sample, "RGB")
        if old_normal[0]:
            detail = custom(material, "Blend machining over authored relief",
                            "return normalize(float3(Original.xy + Detail.xy * .52, Original.z * Detail.z));",
                            u.CustomMaterialOutputType.CMOT_FLOAT3,
                            {"Original":old_normal,"Detail":detail},470,502)
        output(material, *detail, p.MP_NORMAL)
        edit.recompile_material(material)
        save(material)
        report["materials"][path] = "layered paint, 4K satin normal"

def make_material(name, color, roughness, metal, emissive=None):
    existing = load(dest + "/" + name)
    if existing:
        return existing
    material = tools.create_asset(name, dest, u.Material, u.MaterialFactoryNew())
    constant_color(material,color,p.MP_BASE_COLOR,0)
    output(material,*scalar(material,roughness,-250,100),p.MP_ROUGHNESS)
    output(material,*scalar(material,metal,-250,180),p.MP_METALLIC)
    if emissive:
        uv=make_node(material,u.MaterialExpressionTextureCoordinate,-600,280)
        tint=make_node(material,u.MaterialExpressionConstant3Vector,-600,420)
        tint.set_editor_property("constant",u.LinearColor(*emissive,1.))
        glow=custom(material,"Backlit glazing",
                    """float edge = smoothstep(0., .21, min(min(UV.x, UV.y), min(1.-UV.x, 1.-UV.y)));
float mullion = smoothstep(.045, .096, abs(UV.x-.63));
float ceiling = smoothstep(.33, .92, UV.y);
return Tint * edge * lerp(.46, 1.0, mullion) * lerp(1.25, 3.40, ceiling);""",
                    u.CustomMaterialOutputType.CMOT_FLOAT3,{"UV":(uv,""), "Tint":(tint,"")},-250,300)
        output(material,*glow,p.MP_EMISSIVE_COLOR)
    edit.recompile_material(material)
    save(material)
    return material

frame = make_material("M_FleetGlazingFrame",(.036,.048,.061),.41,.71)
glass = {
    "Terellian":make_material("M_TerellianBacklitGlass",(.043,.080,.105),.19,.07,(.48,.75,.94)),
    "Dantari":make_material("M_DantariBacklitGlass",(.068,.065,.043),.22,.07,(.88,.64,.33)),
    "Marakan":make_material("M_MarakanBacklitGlass",(.050,.049,.084),.19,.07,(.58,.63,.90)),
}
u.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.FBX 0")
for ship, row in (() if decal_only else fittings.items()):
    if row["status"] != "fitted":
        continue
    name = "SM_" + ship + "_ExteriorWindows"
    opts = u.FbxImportUI()
    opts.set_editor_property("automated_import_should_detect_type",False)
    opts.set_editor_property("mesh_type_to_import",u.FBXImportType.FBXIT_STATIC_MESH)
    opts.import_materials = False
    opts.import_textures = False
    opts.static_mesh_import_data.auto_generate_collision = False
    mesh = import_asset(source/"Windows"/(name+".fbx"),dest+"/Windows",opts)
    for index, slot in enumerate(mesh.get_editor_property("static_materials")):
        key = str(slot.get_editor_property("imported_material_slot_name"))
        assert key in ("FleetWindowFrame","FleetWindowGlass"),key
        mesh.set_material(index, frame if key == "FleetWindowFrame" else glass[audit[ship]["faction"]])
    save(mesh)
    report["glazing"][ship] = row

# Fine livery tiles preserve the existing Falcon UVs and keep the badge
# mip chain independent from the full hull atlas.
def sharpen_texture(texture):
    values = {"mip_gen_settings":u.TextureMipGenSettings.TMGS_SHARPEN2,
              "compression_settings":u.TextureCompressionSettings.TC_BC7,"lod_bias":0}
    if all(texture.get_editor_property(k)==v for k,v in values.items()):
        return
    for key, value in values.items():
        texture.set_editor_property(key,value)
    save(texture)

tiles = source/"Falcon"
falcon_root="/Game/Models/Falcon/Finish"
tile_uvs=json.loads((tiles/"InsigniaUV.json").read_text(encoding="utf-8"))
tile_assets={}
for name, box in tile_uvs.items():
    texture=load(falcon_root+"/"+name) or import_asset(tiles/(name+".png"),falcon_root)
    sharpen_texture(texture)
    tile_assets[name]=texture

def number_pair(pair):
    return ",".join(f"{value/4096:.9f}" for value in pair)

updated=[]
for name in ("M_FalconLayeredGunmetal","M_FalconLayeredCondition","M_FalconLayeredHull"):
    path=falcon_root+"/"+name
    material=load(path)
    if not material:
        continue
    base = current(material,p.MP_BASE_COLOR)
    if not base[0]:
        continue
    label="Falcon military livery and clean transparent Alliance insignia"
    if isinstance(base[0],u.MaterialExpressionCustom):
        previous=base[0].get_editor_property("description")
        if previous==label:
            updated.append(path)
            continue
        if previous.startswith("Falcon "):
            old_node=edit.get_inputs_for_material_expression(material,base[0])[0]
            old_pin=edit.get_input_node_output_name_for_material_expression(base[0],old_node)
            assert isinstance(old_pin,str),previous
            base=(old_node,old_pin)
    uv=make_node(material,u.MaterialExpressionTextureCoordinate,100,700)
    feeds={"PaintedHull":base}
    paint_sample=next((node for node in edit.get_material_expressions(material)
        if isinstance(node,u.MaterialExpressionTextureSample) and node.get_editor_property("texture")
        and node.get_editor_property("texture").get_name()=="T_Falcon_BlueMarkings_BC"),None)
    if paint_sample:
        sharpen_texture(paint_sample.get_editor_property("texture"))
        paint=custom(material,"Painted panel specular response",
                     "return lerp(.42,.19,smoothstep(.10,.88,Alpha));",
                     u.CustomMaterialOutputType.CMOT_FLOAT1,{"Alpha":(paint_sample,"A")},800,30)
        output(material,*paint,p.MP_SPECULAR)
    shader=["float3 Result = PaintedHull;"]
    if paint_sample:
        tint=make_node(material,u.MaterialExpressionVectorParameter,530,550)
        tint.set_editor_property("parameter_name","LiveryTint")
        tint.set_editor_property("group","Livery")
        tint.set_editor_property("default_value",u.LinearColor(.54,.56,.59,1.))
        strength=make_node(material,u.MaterialExpressionScalarParameter,530,620)
        strength.set_editor_property("parameter_name","LiveryTintStrength")
        strength.set_editor_property("group","Livery")
        strength.set_editor_property("default_value",1. if name=="M_FalconLayeredHull" else 0.)
        feeds.update({"PaintColor":(tint,"RGB"),"SourcePaint":(paint_sample,"RGB"),
                      "PaintAlpha":(paint_sample,"A"),"TintStrength":(strength,"")})
        shader.append("""
float blueTint=smoothstep(.015,.10,SourcePaint.b-min(SourcePaint.r,SourcePaint.g));
float finishShade=clamp(.78+dot(SourcePaint,float3(.2126,.7152,.0722)),.78,1.05);
Result=lerp(Result,PaintColor*finishShade,blueTint*smoothstep(.12,.95,PaintAlpha)*saturate(TintStrength));
float legacyMin=min(SourcePaint.r,min(SourcePaint.g,SourcePaint.b));
float legacyMax=max(SourcePaint.r,max(SourcePaint.g,SourcePaint.b));
float legacyInk=smoothstep(.065,.24,legacyMin)*(1.-smoothstep(.025,.105,legacyMax-legacyMin));
float3 BadgeUnderpaint=lerp(float3(.012,.037,.087),PaintColor*finishShade,saturate(TintStrength));""")
    for i,(tile,box) in enumerate(tile_uvs.items()):
        left,top,right,bottom=box
        local=custom(material,"Atlas to badge tile",
            f"return (UV-float2({number_pair((left,top))}))/float2({number_pair((right-left,bottom-top))});",
            u.CustomMaterialOutputType.CMOT_FLOAT2,{"UV":(uv,"")},310,700+i*240)
        sample=make_node(material,u.MaterialExpressionTextureSample,505,710+i*240)
        sample.set_editor_property("texture",tile_assets[tile])
        sample.set_editor_property("sampler_type",u.MaterialSamplerType.SAMPLERTYPE_COLOR)
        connect(*local,sample,"UVs")
        feeds["Local"+str(i)]=local
        feeds["Tile"+str(i)]=(sample,"RGB")
        feeds["Opacity"+str(i)]=(sample,"A")
        shader.append(f"""
float2 pos{i} = Local{i};
float margin{i} = min(min(pos{i}.x,pos{i}.y),min(1-pos{i}.x,1-pos{i}.y));
float coverage{i}=step(0.,margin{i})*Opacity{i};
Result=lerp(Result,min(Tile{i}*.82,.78),coverage{i});""")
        if paint_sample:
            # Replace the neutral legacy badge ink while retaining the surrounding paint.
            shader.insert(-1,
                f"Result=lerp(Result,BadgeUnderpaint,PaintAlpha*legacyInk*smoothstep(0.,.055,min(min(Local{i}.x,Local{i}.y),min(1.-Local{i}.x,1.-Local{i}.y))));")
    shader.append("return Result;")
    color=custom(material,label,"\n".join(shader),u.CustomMaterialOutputType.CMOT_FLOAT3,feeds,900,710)
    output(material,*color,p.MP_BASE_COLOR)
    edit.recompile_material(material)
    save(material)
    updated.append(path)

# Alliance small craft share the Falcon's alloy and paint treatment, with
# individual military panel masks and transparent insignia where UV tiles are used.
alliance_folder = source / "AllianceFighters"
alliance_manifest = alliance_folder / "FighterLiveries.json"
alliance_liveries = {}
if alliance_manifest.is_file():
    for ship, entry in json.loads(alliance_manifest.read_text(encoding="utf-8")).items():
        material = load(entry["material"])
        assert isinstance(material, u.Material), entry["material"]
        label = ("Zodiac role paint and alloy" if ship == "Zodiac"
                 else "Alliance fighter gunmetal and painted military panels")
        base, _ = current(material, p.MP_BASE_COLOR)
        if isinstance(base, u.MaterialExpressionCustom) and base.get_editor_property("description") == label:
            alliance_liveries[ship] = entry["material"]
            continue

        folder = f"/Game/Models/{ship}/Finish"

        def sample_art(name, x, y, reimport=False):
            texture = (None if reimport else load(folder + "/" + name)) or import_asset(alliance_folder / (name + ".png"), folder)
            sharpen_texture(texture)
            if reimport:
                save(texture)
            sample = make_node(material, u.MaterialExpressionTextureSample, x, y)
            sample.set_editor_property("texture", texture)
            sample.set_editor_property("sampler_type", u.MaterialSamplerType.SAMPLERTYPE_COLOR)
            return sample

        paint_sample = sample_art(entry["atlas"], -420, -260, reimport=True)
        tint = next((node for node in edit.get_material_expressions(material)
                     if isinstance(node, u.MaterialExpressionVectorParameter)
                     and str(node.get_editor_property("parameter_name")) == "LiveryTint"), None)
        tint = tint or make_node(material, u.MaterialExpressionVectorParameter, -420, -70)
        tint.set_editor_property("parameter_name", "LiveryTint")
        tint.set_editor_property("group", "Livery")
        # Blue-grey matches the existing military skins' painted areas.
        tint.set_editor_property("default_value", u.LinearColor(.012, .047, .136, 1.))
        uv = make_node(material, u.MaterialExpressionTextureCoordinate, -630, 240)
        feeds = {"Tone": (paint_sample, "R"), "Paint": (paint_sample, "A"), "LiveryTint": (tint, "RGB")}
        shader = ["""
float shade = saturate(.38 + Tone * 1.15);
float3 metal = shade * float3(.17,.213,.266);
float3 paint = LiveryTint * clamp(.73 + Tone * .90,.73,1.18);
"""]
        if ship == "Zodiac":
            accent = make_node(material, u.MaterialExpressionScalarParameter, -410, 80)
            accent.set_editor_property("parameter_name", "LiveryAccentStrength")
            accent.set_editor_property("group", "Livery")
            accent.set_editor_property("default_value", 0.)
            feeds["AccentStrength"] = accent, ""
            feeds["UV"] = uv, ""
            shader.append("""
// The canted panel and its mirror use the leftmost paint island of the atlas.
float goldPanel = 1. - smoothstep(.349,.358,UV.x);
paint = lerp(paint,float3(.48,.25,.048) * clamp(.78 + Tone * .75,.78,1.16),goldPanel * AccentStrength);""")
        shader.append("float3 result = lerp(metal, paint, smoothstep(.24,.67,Paint));")
        surface_feeds = {"Paint": (paint_sample, "A")}
        surface_shader = ["float coverage=smoothstep(.24,.67,Paint);"]
        for index, (badge, box) in enumerate(entry["badges"].items()):
            left, top, right, bottom = box
            local = custom(material, "Atlas to Alliance insignia tile",
                f"return (UV-float2({number_pair((left,top))}))/float2({number_pair((right-left,bottom-top))});",
                u.CustomMaterialOutputType.CMOT_FLOAT2, {"UV": (uv, "")}, -400, 240 + index * 200)
            sample = sample_art(badge, -110, 240 + index * 200)
            connect(*local, sample, "UVs")
            feeds[f"TileUV{index}"] = local
            feeds[f"Badge{index}"] = sample, "RGB"
            feeds[f"Opacity{index}"] = sample, "A"
            surface_feeds[f"TileUV{index}"] = local
            surface_feeds[f"Opacity{index}"] = sample, "A"
            shader.append(f"""
float2 tile{index}=TileUV{index};
float inside{index}=step(0.,min(min(tile{index}.x,tile{index}.y),min(1.-tile{index}.x,1.-tile{index}.y)));
result=lerp(result,Badge{index}*.47,inside{index}*Opacity{index});""")
            surface_shader.append(f"""
float2 tile{index}=TileUV{index};
float inside{index}=step(0.,min(min(tile{index}.x,tile{index}.y),min(1.-tile{index}.x,1.-tile{index}.y)));
coverage=max(coverage,inside{index}*Opacity{index});""")
        shader.append("return result;")
        surface_shader.append("return coverage;")
        color = custom(material, label, "\n".join(shader), u.CustomMaterialOutputType.CMOT_FLOAT3, feeds, 330, -200)
        output(material, *color, p.MP_BASE_COLOR)
        coated = custom(material, "Combined insignia and color coat coverage", "\n".join(surface_shader),
                         u.CustomMaterialOutputType.CMOT_FLOAT1, surface_feeds, 65, 100)
        for prop, title, body, y in (
            (p.MP_METALLIC, "Satin alloy and dielectric paint", "return lerp(.66,.035,Paint);", 50),
            (p.MP_ROUGHNESS, "Separate alloy and paint roughness", "return lerp(.57,.61,Paint);", 180),
            (p.MP_SPECULAR, "Reduce sheen on painted panels", "return lerp(.30,.13,Paint);", 305),
        ):
            layer = custom(material, title, body, u.CustomMaterialOutputType.CMOT_FLOAT1,
                           {"Paint": coated}, 330, y)
            output(material, *layer, prop)
        edit.recompile_material(material)
        save(material)
        alliance_liveries[ship] = entry["material"]
        u.log(f"ALLIANCE_LIVERY {ship} {entry['material']}")
report["alliance_liveries"] = alliance_liveries

# Support markings use actor primitive data so shared warship and civilian hulls
# keep their own finish when they are not operating as fleet support variants.
fleet_role_materials = {}
for ship in ("Baikal", "Berents", "Spectre", "Volnaris", "CargoA", "CargoB", "CargoC", "TankerA", "TankerB"):
    record = audit.get(ship)
    if not record:
        continue
    axis = max(range(2), key=record["bounds"].__getitem__)
    half_length = float(record["bounds"][axis])
    coordinate = "XY"[axis]
    for row in record["bindings"]:
        path = row["material"]
        if path in fleet_role_materials or path not in report["materials"]:
            continue
        material = load(path)
        base = current(material, p.MP_BASE_COLOR)
        label = "Fleet support role identification bands"
        if isinstance(base[0], u.MaterialExpressionCustom) and base[0].get_editor_property("description") == label:
            if any(isinstance(node, u.MaterialExpressionPreSkinnedPosition)
                   for node in edit.get_inputs_for_material_expression(material, base[0])):
                local = make_node(material, u.MaterialExpressionLocalPosition, 220, -400)
                connect(local, "", base[0], "Local")
                edit.recompile_material(material)
                save(material)
            fleet_role_materials[path] = ship
            continue
        local = make_node(material, u.MaterialExpressionLocalPosition, 220, -400)
        role = make_node(material, u.MaterialExpressionVectorParameter, 220, -540)
        role.set_editor_property("parameter_name", "FleetRolePaint")
        role.set_editor_property("group", "Livery")
        role.set_editor_property("default_value", u.LinearColor(0., 0., 0., 0.))
        role.set_editor_property("use_custom_primitive_data", True)
        role.set_editor_property("primitive_data_index", 12)
        code = f"""
float longitudinal = Local.{coordinate.lower()} / {half_length:.6f};
float wideBand = 1.-smoothstep(.036,.042,abs(longitudinal-.24));
float trimBand = 1.-smoothstep(.010,.015,abs(longitudinal-.32));
float coverage = max(wideBand,trimBand)*Enabled;
float bodyValue = dot(Body,float3(.2126,.7152,.0722));
return lerp(Body,Role * clamp(.74+bodyValue*.7,.74,1.),coverage);"""
        color = custom(material, label, code, u.CustomMaterialOutputType.CMOT_FLOAT3,
                       {"Body": base, "Local": (local, ""), "Role": (role, "RGB"), "Enabled": (role, "A")}, 980, -260)
        output(material, *color, p.MP_BASE_COLOR)
        edit.recompile_material(material)
        save(material)
        fleet_role_materials[path] = ship
        u.log(f"FLEET_ROLE_MARKINGS {ship} {path}")
report["fleet_role_materials"] = fleet_role_materials

# Ask streaming for the highest available mip only on the hull artwork.
# This leaves global streaming budgets and non-color material maps alone.
seen_artwork=set()
for path in report["materials"]:
    material=load(path)
    for texture in edit.get_used_textures(material):
        if (isinstance(texture,u.Texture2D) and texture.get_editor_property("srgb") and
            texture.get_path_name().startswith("/Game/Models/") and texture.get_path_name() not in seen_artwork):
            if any(token in texture.get_name().lower() for token in ("_orm","_normal","_bump","_spec","_glow")):
                continue
            seen_artwork.add(texture.get_path_name())
            sharpen_texture(texture)
report["decal_tiles"] = updated
report["sharpened_artwork"] = sorted(seen_artwork)

(review/"applied.json").write_text(json.dumps(report,indent=2),encoding="utf-8")
u.log("FLEET_HULL_PASS_MATERIALS "+str(len(report["materials"]))+" GLAZING "+str(len(report["glazing"])))
if os.environ.get("SSW_FLEET_DEFER_QUIT") != "1":
    u.SystemLibrary.quit_editor()
