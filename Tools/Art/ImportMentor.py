"""Offline Unreal commandlet for the dedicated CVL-9 model. No renderer needed."""
from pathlib import Path
import unreal as u

for fighter in ('Falcon','Raptor'):
    asset=u.load_asset(f'/Game/Models/{fighter}/{fighter}')
    u.log(f'PARK_CHECK {fighter} {asset.get_bounds()}')
for hull in (('Mentor',) if '-MentorOnly' in u.SystemLibrary.get_command_line() else ('Mentor','Varkesh')):
    wide=hull=='Varkesh'
    dst=f'/Game/Models/{hull}'
    lib=u.EditorAssetLibrary
    tools=u.AssetToolsHelpers.get_asset_tools()
    u.SystemLibrary.execute_console_command(None,'Interchange.FeatureFlags.Import.FBX 0')
    options=u.FbxImportUI()
    options.import_as_skeletal=False
    options.import_materials=False
    options.import_textures=False
    options.automated_import_should_detect_type=False
    options.mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH
    data=options.static_mesh_import_data
    data.combine_meshes=True
    data.auto_generate_collision=False
    data.generate_lightmap_u_vs=False
    data.one_convex_hull_per_ucx=True
    data.import_uniform_scale=1.0
    task=u.AssetImportTask()
    task.destination_path=dst
    task.destination_name=f'SM_{hull}'
    task.filename=str(Path(u.Paths.project_dir())/f'ArtSource/Assets/{hull}/SM_{hull}.fbx')
    task.automated=True
    task.replace_existing=True
    task.options=options
    task.factory=u.FbxFactory()
    tools.import_asset_tasks([task])
    mesh=u.load_asset(dst+f'/SM_{hull}')
    assert mesh
    bounds=mesh.get_bounds()
    collision=len(mesh.get_editor_property('body_setup').get_editor_property('agg_geom').get_editor_property('convex_elems'))
    u.log(f'{hull} geometry {bounds.origin} {bounds.box_extent} convex={collision}')
    assert abs(bounds.box_extent.x-(526.5 if wide else 488))<.1 and abs(bounds.box_extent.y-(401.36 if wide else 262.88))<.1
    assert abs(bounds.origin.x-(47.5 if wide else 39))<.1 and collision==(35 if wide else 58)
    colors={'Titanium':(.38,.455,.52),'FleetBlue':(.035,.135,.28),'FlightDeck':(.075,.102,.134),
            'Machinery':(.025,.045,.075),'Ivory':(.78,.80,.73),'Guidance':(.09,.68,1),'Amber':(1,.39,.058)}
    if wide:
        colors.update(Titanium=(.14,.045,.055),FleetBlue=(.29,.023,.015),FlightDeck=(.058,.048,.06),
                      Machinery=(.01,.009,.018),Ivory=(.81,.48,.21),Guidance=(1,.22,.035),Amber=(1,.78,.21))
    mel=u.MaterialEditingLibrary
    slots=[str(x.material_slot_name) for x in mesh.get_editor_property('static_materials')]
    assert set(slots)==set(colors),slots
    for i,key in enumerate(slots):
        name=f'M_{hull}_'+key
        if lib.does_asset_exist(dst+'/'+name):
            mesh.set_material(i,u.load_asset(dst+'/'+name))
            continue
        mat=tools.create_asset(name,dst,u.Material,u.MaterialFactoryNew())
        v=mel.create_material_expression(mat,u.MaterialExpressionConstant3Vector,-400,0)
        v.set_editor_property('constant',u.LinearColor(*colors[key],1))
        assert mel.connect_material_property(v,'',u.MaterialProperty.MP_BASE_COLOR)
        if key in ('Guidance','Amber'):
            glow=mel.create_material_expression(mat,u.MaterialExpressionConstant3Vector,-400,-200)
            glow.set_editor_property('constant',u.LinearColor(*(x*4 for x in colors[key]),1))
            assert mel.connect_material_property(glow,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
        for y,val,prop in [(180,.42 if key=='Titanium' else .18,u.MaterialProperty.MP_METALLIC),
                           (300,.76 if key=='FlightDeck' else .43,u.MaterialProperty.MP_ROUGHNESS)]:
            c=mel.create_material_expression(mat,u.MaterialExpressionConstant,-400,y)
            c.set_editor_property('r',val)
            assert mel.connect_material_property(c,'',prop)
        mel.recompile_material(mat)
        assert lib.save_loaded_asset(mat,False)
        mesh.set_material(i,mat)
    assert lib.save_loaded_asset(mesh,False)
    u.log(hull+'_IMPORT_VERIFIED')
