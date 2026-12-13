"""Install hull service hatches and registry meshes on the exterior presentation."""
import unreal as u, json
from pathlib import Path
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
root=Path(u.Paths.project_dir())
src=root/'ArtSource/Assets/Orion/Hull'
dest='/Game/Models/Orion/Windows'
V=u.Vector
tools=u.AssetToolsHelpers.get_asset_tools()
name='SM_OrionRegistry'
if not assets.does_asset_exist(dest+'/'+name):
    opt=u.FbxImportUI()
    opt.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_textures=False,import_materials=False,automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH))
    opt.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=False))
    task=u.AssetImportTask()
    task.set_editor_properties(dict(filename=str(src/(name+'.fbx')),destination_path=dest,destination_name=name,options=opt,automated=True,save=True))
    tools.import_asset_tasks([task])
reg=assets.load_asset(dest+'/'+name)
assert reg
u.log('RegBounds '+str(reg.get_bounding_box()))
def finish(name,color,glow):
    edit=u.MaterialEditingLibrary
    mat=assets.load_asset(dest+'/'+name) if assets.does_asset_exist(dest+'/'+name) else tools.create_asset(name,dest,u.Material,u.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    for i,(value,pin) in enumerate([(color,u.MaterialProperty.MP_BASE_COLOR),(glow,u.MaterialProperty.MP_EMISSIVE_COLOR)]):
        c=edit.create_material_expression(mat,u.MaterialExpressionConstant3Vector,-300,i*220)
        c.set_editor_property('constant',u.LinearColor(*value,1))
        assert edit.connect_material_property(c,'',pin)
    edit.set_material_usage(mat,u.MaterialUsage.MATUSAGE_NANITE)
    edit.set_material_usage(mat,u.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False)
    return mat
paint=finish('M_OrionRegistryPaint',(.78,.87,.96),(.055,.074,.096))
lamp=finish('M_OrionHullLamp',(.6,.74,.84),(4,5,6))
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
frame,leaf=[assets.load_asset('/Game/Models/Orion/Hatches/SM_OrionHatch_Single_'+k) for k in ('Frame','Leaf')]
housing=assets.load_asset('/Game/Models/Orion/Hatches/M_OrionBrushedTitanium')
cube=assets.load_asset('/Engine/BasicShapes/Cube')
assert frame and leaf and housing
groups=list(layout.get_editor_property('mesh_groups'))
def pack(mesh,mat,transforms):
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=mesh,transforms=transforms,materials=[mat] if mat else [],walk_collision=False))
    groups.append(g)
def mine(g):
    m=g.get_editor_property('mesh')
    if m in (reg,frame,leaf):return True
    return m==cube and (lamp in g.get_editor_property('materials') or (housing in g.get_editor_property('materials') and len(g.get_editor_property('transforms'))==4 and all(abs(t.translation.z-16200)<40 for t in g.get_editor_property('transforms'))))
groups=[g for g in groups if not mine(g)]
ports=[]
for site in json.loads((src/'OuterHatches.json').read_text()):
    normal=V(*site['normal'])
    turn=u.MathLibrary.make_rot_from_yz(normal,V(0,0,1))
    t=u.Transform(rotation=turn)
    t.translation=V(*site['pos_m'])*100+normal*5-t.transform_location(V(0,0,115.5))
    ports.append(t)
pack(frame,None,ports)
pack(leaf,None,ports)
letters=[]
shrouds=[]
lenses=[]
b=reg.get_bounds()
u.log('RegistryExtent '+str(b.box_extent))
assert b.box_extent.z>0
for side in (-1,1):
    e=b.box_extent
    yaw=0 if e.x>e.y else 90
    t=u.Transform(rotation=u.Rotator(yaw=yaw+(180 if side<0 else 0)),scale=V(1650/max(e.x,e.y),1650/max(e.x,e.y),172.5/e.z))
    t.translation=V(4800,side*3468,15944)-t.transform_location(b.origin)
    letters.append(t)
    for x in (3920,5680):
        shrouds.append(u.Transform(location=V(x,side*3900,16199),scale=V(1.6,1.25,.28)))
        lenses.append(u.Transform(location=V(x,side*3858,16181),scale=V(1.2,.34,.14)))
pack(reg,paint,letters)
pack(cube,housing,shrouds)
pack(cube,lamp,lenses)
layout.set_editor_property('mesh_groups',groups)
assert assets.save_loaded_asset(layout,False)
u.log('RegistryInstalled '+str(len(ports)))
