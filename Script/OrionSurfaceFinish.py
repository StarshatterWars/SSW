"""Refresh Orion-only wall paint and recover the donor finishes hidden by grey overrides."""
import unreal as u
a=u.get_editor_subsystem(u.EditorAssetSubsystem)
ed=u.MaterialEditingLibrary
def get(o,k):return o.get_editor_property(k)
def instanced(mat):
    assert mat and mat.get_name()!='WorldGridMaterial'
    while isinstance(mat,u.MaterialInstance):mat=get(mat,'parent')
    if not get(mat,'used_with_instanced_static_meshes'):
        mat.set_editor_property('used_with_instanced_static_meshes',True)
        ed.recompile_material(mat)
        assert a.save_loaded_asset(mat,False)
# Wide guards need a lit enamel rather than the small unlit route stripe.
folder='/Game/Models/Orion/Engineering'
paint='M_OrionServiceEnamel'
path=folder+'/'+paint
if not a.does_asset_exist(path):
    enamel=u.AssetToolsHelpers.get_asset_tools().create_asset(paint,folder,u.Material,u.MaterialFactoryNew())
    enamel.set_editor_property('used_with_instanced_static_meshes',True)
    prop=u.MaterialProperty
    for i,(output,value) in enumerate(((prop.MP_BASE_COLOR,(.086,.191,.332)),(prop.MP_METALLIC,.18),
                                      (prop.MP_ROUGHNESS,.43),(prop.MP_EMISSIVE_COLOR,(.004,.009,.017)))):
        rgb=isinstance(value,tuple)
        node=ed.create_material_expression(enamel,u.MaterialExpressionConstant3Vector if rgb else u.MaterialExpressionConstant,-300,i*180)
        if rgb:node.set_editor_property('constant',u.LinearColor(*value,1.))
        else:node.set_editor_property('r',value)
        assert ed.connect_material_property(node,'',output)
    ed.recompile_material(enamel)
    assert a.save_loaded_asset(enamel,False)
wall=a.load_asset('/Game/Models/Orion/Corridors/M_OrionCorridorWallOpaqueTwoSided')
node=ed.get_material_property_input_node(wall,u.MaterialProperty.MP_BASE_COLOR)
assert isinstance(node,u.MaterialExpressionConstant3Vector)
node.set_editor_property('constant',u.LinearColor(.205,.302,.388,1))
ed.recompile_material(wall)
assert a.save_loaded_asset(wall,False)
layout=a.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
groups=list(get(layout,'mesh_groups'))
counts={}
for g in groups:
    mesh=get(g,'mesh')
    if not mesh:continue
    name=mesh.get_name()
    materials=list(get(g,'materials'))
    if name=='SM_OrionCorridorWall_RecessedStripe':
        assert materials[0]==wall and 'DeckBand' in materials[1].get_name()
    elif name in ('SM_Pipeline_A_4m','SM_Pipeline_B_4m','Fenris_Corridor_StairStep_01_001'):
        original=[get(s,'material_interface') for s in get(mesh,'static_materials')]
        if materials!=original:
            assert all(m.get_name() in ('M_OrionMezzanineSlate','M_OrionCorridorCeilingCharcoal') for m in materials)
            g.set_editor_property('materials',original)
        for m in original:instanced(m)
    elif name=='SM_OrionCeilingPipe_6m':
        assert len(materials)==4
        materials[3]=a.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandOrange')
        instanced(materials[3])
        g.set_editor_property('materials',materials)
    else:continue
    counts[name]=counts.get(name,0)+len(get(g,'transforms'))
layout.set_editor_property('mesh_groups',groups)
assert a.save_loaded_asset(layout,False)
u.log('LENS '+str(counts))
