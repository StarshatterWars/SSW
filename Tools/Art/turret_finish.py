"""Layer weapon machining over the authored turret and base materials in UE."""
import json
from pathlib import Path
import unreal as u

root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
edit=u.MaterialEditingLibrary
p=u.MaterialProperty
def save(asset):
    assert assets.save_loaded_asset(asset, False), asset.get_path_name()

def load(path):
    return assets.load_asset(path) if assets.does_asset_exist(path) else None

def make_node(material, cls, x, y):
    return edit.create_material_expression(material, cls, x, y)

def connect(source, pin, node, target):
    assert edit.connect_material_expressions(source, pin, node, target), target

def output(material, source, pin, prop):
    assert edit.connect_material_property(source, pin, prop), str(prop)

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
normal=load('/Game/Models/FleetFinish/T_FleetMachining_N')
assert normal
report={}
seen=set()
tag='SSW turret finish v1'
for folder in ['/Game/Models/Weapons/Turret/', '/Game/Models/Weapons/TurretBase/']:
    for path in assets.list_assets(folder,True,False):
        mesh=load(path)
        if not isinstance(mesh,u.StaticMesh):continue
        report[path]=[]
        for index,slot in enumerate(mesh.get_editor_property('static_materials')):
            mat=slot.get_editor_property('material_interface')
            if not mat:continue
            key=mat.get_path_name()
            # Isolate the ground variants from other installations sharing donor materials.
            if key.split('.')[0] in ('/Game/Models/Ground/_Shared/M_AAA2Turret_S','/Game/Models/Ground/_Shared/M_Turret'):
                target='/Game/Models/Weapons/Turret/'+('SAM1/M_SamRackFinish' if mat.get_name()=='M_Turret' else 'AAACannon/M_AAARackFinish')
                mat=load(target) or assets.duplicate_asset(key,target)
                assert mat
                mesh.set_material(index,mat)
                save(mesh)
                key=mat.get_path_name()
            report[path].append(key)
            if key in seen or not isinstance(mat,u.Material) or not key.startswith('/Game/Models/Weapons/Turret'):continue
            seen.add(key)
            base=current(mat,p.MP_BASE_COLOR)
            if not base[0] or mat.get_editor_property('blend_mode')!=u.BlendMode.BLEND_OPAQUE:continue
            if isinstance(base[0],u.MaterialExpressionCustom) and base[0].get_editor_property('description')==tag:continue
            uv=make_node(mat,u.MaterialExpressionTextureCoordinate,-500,780)
            uv.set_editor_property("u_tiling",1.5)
            uv.set_editor_property("v_tiling",1.5)
            tex=make_node(mat,u.MaterialExpressionTextureSample,-250,780)
            tex.set_editor_property('texture',normal)
            tex.set_editor_property('sampler_type',u.MaterialSamplerType.SAMPLERTYPE_NORMAL)
            connect(uv,'',tex,'UVs')
            detail=(tex,'RGB')
            old=current(mat,p.MP_NORMAL)
            n={'Detail':detail}
            code='return normalize(float3(Detail.xy*.58,Detail.z));'
            if old[0]:
                n['Prior']=old
                code='return normalize(float3(Prior.xy+Detail.xy*.48,Prior.z*Detail.z));'
            output(mat,*custom(mat,'Machined relief',code,u.CustomMaterialOutputType.CMOT_FLOAT3,n,340,820),p.MP_NORMAL)
            # Anti-aliased inset armour joints. Fade as texels converge.
            seams=custom(mat,'Panel recesses',"""
float2 q=UV*float2(6.,9.);
float2 fw=max(fwidth(q),.0001);
float2 d=abs(frac(q+.5)-.5);
float2 lines=1.-smoothstep(.006,.012+fw,d);
return max(lines.x,lines.y)*(1.-smoothstep(.01,.15,max(fw.x,fw.y)));
""",u.CustomMaterialOutputType.CMOT_FLOAT1,{'UV':(uv,'')},-160,440)
            tint=custom(mat,tag,"""
float3 c=Paint.rgb;
float l=dot(c,float3(.213,.715,.072));
float coverage=smoothstep(.025,.20,max(max(c.r,c.g),c.b)-min(min(c.r,c.g),c.b));
float3 metal=lerp(float3(.018,.023,.032),float3(.58,.65,.71),saturate(l*1.2));
return lerp(metal,c,coverage)*(1.-.40*Joint);
""",u.CustomMaterialOutputType.CMOT_FLOAT3,{'Paint':base,'Joint':seams},430,-200)
            output(mat,*tint,p.MP_BASE_COLOR)
            for prop,mid,y in [(p.MP_ROUGHNESS,.40,270),(p.MP_METALLIC,.59,440)]:
                prior=current(mat,prop)
                feeds={'Joint':seams}
                code='float finish='+str(mid)+';'
                if prior[0]:
                    feeds['OldValue']=prior
                    code+='finish=lerp(finish,OldValue.r,.45);'
                code+='return lerp(finish,'+('0.69' if prop==p.MP_ROUGHNESS else '0.15')+',Joint);'
                output(mat,*custom(mat,'Machined panel response',code,u.CustomMaterialOutputType.CMOT_FLOAT1,feeds,480,y),prop)
            edit.recompile_material(mat)
            save(mat)
            u.log('[TurretFinish] '+key)
assert all(report.values())
for w in json.loads((root/'Content/GameData/Weapons/wep.json').read_bytes()):
    for key in ('Turret','TurretBase'):
        if w.get(key):assert any(path.endswith('.'+w[key]) for path in report),w[key]
(root/'Saved/OrionQA/TurretSlots.json').write_text(json.dumps(report,indent=2))
u.log('[TurretFinish] checked '+str(len(report))+' meshes and '+str(len(seen))+' materials')
