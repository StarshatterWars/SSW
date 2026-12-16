"""Run with UnrealEditor-Cmd after ExportOrionLogistics.py. Retain 1:1 units and the original Fab finishes."""
import unreal as u
from pathlib import Path
root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
tools=u.AssetToolsHelpers.get_asset_tools()
def collision_count(obj):
    geom=obj.get_editor_property('body_setup').get_editor_property('agg_geom')
    return sum(len(geom.get_editor_property(k)) for k in ('box_elems','convex_elems','sphere_elems','sphyl_elems'))
folder='/Game/Models/Orion/Equipment/Logistics'
import json
source=root/'ArtSource/GameFBX/OrionEquipment/Logistics'
verify='-VerifyFabColors' in u.SystemLibrary.get_command_line()
edit=u.MaterialEditingLibrary
def fab_material(key,values):
    label='M_'+key
    path=folder+'/'+label
    if assets.does_asset_exist(path):
        material=assets.load_asset(path)
        if not material.get_editor_property('used_with_instanced_static_meshes'):
            assert not verify,path
            material.set_editor_property('used_with_instanced_static_meshes',True)
            edit.recompile_material(material)
            assert assets.save_loaded_asset(material,False)
        return material
    assert not verify,path
    material=tools.create_asset(label,folder,u.Material,u.MaterialFactoryNew())
    material.set_editor_property('used_with_instanced_static_meshes',True)
    paint=edit.create_material_expression(material,u.MaterialExpressionConstant3Vector,-360,-160)
    paint.set_editor_property('constant',u.LinearColor(*values[:3],1.0))
    assert edit.connect_material_property(paint,'',u.MaterialProperty.MP_BASE_COLOR)
    for i,prop in enumerate((u.MaterialProperty.MP_METALLIC,u.MaterialProperty.MP_ROUGHNESS)):
        node=edit.create_material_expression(material,u.MaterialExpressionConstant,-360,i*120)
        node.set_editor_property('r',values[i+3])
        assert edit.connect_material_property(node,'',prop)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material,False)
    return material
for name in ('SM_OrionAircraftTug','SM_OrionSupplyCrate','SM_OrionMissileCrate'):
    path=folder+'/'+name
    pbr=json.loads((source/(name+'.json')).read_text())
    palette={k:fab_material(k,v) for k,v in pbr.items()}
    obj=assets.load_asset(path) if assets.does_asset_exist(path) else None
    if not obj or set(str(v.material_slot_name) for v in obj.get_editor_property('static_materials'))!=set(pbr):
        assert not verify,name
        task=u.AssetImportTask()
        task.filename=str(root/'ArtSource/GameFBX/OrionEquipment/Logistics'/(name+'.fbx'))
        task.destination_path=folder
        task.destination_name=name
        task.automated=True
        task.replace_existing=True
        task.replace_existing_settings=True
        task.save=False
        options=u.FbxImportUI()
        options.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_materials=False,import_textures=False))
        options.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=True,generate_lightmap_u_vs=False))
        task.options=options
        tools.import_asset_tasks([task])
    obj=assets.load_asset(path)
    assert obj,path
    b=obj.get_bounding_box()
    slots=[str(s.material_slot_name) for s in obj.get_editor_property('static_materials')]
    u.log(f'LOGISTICS {name} {b.min} {b.max} {slots} collision={collision_count(obj)}')
    assert abs(b.min.z)<1 and abs(b.max.z-(98 if 'Missile' in name else 173))<2 and collision_count(obj)>0
    assert set(slots)==set(pbr),(name,slots,pbr.keys())
    for i,slot in enumerate(slots):
        if verify:assert obj.get_material(i)==palette[slot],slot
        if obj.get_material(i)!=palette[slot]:obj.set_material(i,palette[slot])
    if not verify:assert assets.save_loaded_asset(obj,False)
u.log('LOGISTICS_IMPORT_OK')
