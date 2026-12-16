"""Import standalone Orion shop assemblies and verify deck contact and front marker."""
from pathlib import Path
import unreal as u

def run():
    folder=Path(u.Paths.project_dir())/'ArtSource/GameFBX/OrionEquipment/MachineShop'
    dest='/Game/Models/Orion/Equipment/MachineShop'
    assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
    u.SystemLibrary.execute_console_command(None,'Interchange.FeatureFlags.Import.FBX 0')
    sources=sorted(folder.glob('SM_Orion*.fbx'))
    assert len(sources)==6
    for source in sources:
        task=u.AssetImportTask()
        task.filename=str(source)
        task.destination_path=dest
        task.destination_name=source.stem
        task.automated=True
        task.replace_existing=True
        options=u.FbxImportUI()
        options.automated_import_should_detect_type=False
        options.mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH
        options.import_materials=False
        options.import_textures=False
        options.static_mesh_import_data.combine_meshes=True
        options.static_mesh_import_data.auto_generate_collision=True
        options.static_mesh_import_data.normal_import_method=u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
        task.options=options
        u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        m=assets.load_asset(dest+'/'+source.stem)
        geo=m.get_editor_property('body_setup').get_editor_property('agg_geom')
        assert any(geo.get_editor_property(n) for n in ('convex_elems','box_elems'))
        slots=[str(s.material_slot_name) for s in m.static_materials]
        u.log('OrionShop slots '+str(slots))
        for i,name in enumerate(slots):
            assert name.startswith('OrionIndustrial'),name
            mat=assets.load_asset('/Game/Models/Orion/Equipment/LowerDeckIndustrial/'+name)
            assert mat,name
            m.set_material(i,mat)
        b=m.get_bounds()
        assert abs(b.origin.z-b.box_extent.z)<.2 and 65<b.box_extent.z<125,b
        assert assets.save_loaded_asset(m,False)
        u.log('ShopBound '+str((source.stem,b.origin,b.box_extent)))
        # The vise handle overhang must be on the service side after FBX conversion.
        if source.stem.endswith('FittingBench'):
            assert b.origin.y>3 and b.box_extent.x>130
run()
