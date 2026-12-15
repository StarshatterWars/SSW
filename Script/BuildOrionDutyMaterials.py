"""Build the four cooked crew materials from Fab's original fabric maps."""
import unreal as u

root = '/Game/Outfits/Shirt_Combat_Pants_Cargo/Shirt_Combat_Pants_Cargo/Textures/'
dest = '/Game/OrionWardrobe/Equipment'
lib = u.MaterialEditingLibrary
for garment in ('Shirt_Combat', 'Pants_Cargo'):
    for colour in ('Blue', 'Green'):
        name = 'M_Orion_' + garment + '_' + colour
        path = dest + '/' + name
        mat = (u.load_asset(path) if u.EditorAssetLibrary.does_asset_exist(path)
               else u.AssetToolsHelpers.get_asset_tools().create_asset(
                   name, dest, u.Material, u.MaterialFactoryNew()))
        lib.delete_all_material_expressions(mat)
        lib.set_material_usage(mat, u.MaterialUsage.MATUSAGE_SKELETAL_MESH)
        for row, (suffix, outputs) in enumerate((
            (colour + '_BaseColor', [('', 'BASE_COLOR')]),
            ('Normal', [('', 'NORMAL')]),
            ('OcclusionRoughnessMetallic', [('R', 'AMBIENT_OCCLUSION'), ('G', 'ROUGHNESS'), ('B', 'METALLIC')])
        )):
            tex = u.load_asset(root + garment + '/T_' + garment + '_' + suffix)
            assert tex, suffix
            node = lib.create_material_expression(mat, u.MaterialExpressionTextureSample, -480, row * 320)
            node.set_editor_property('texture', tex)
            if row == 1:
                node.set_editor_property('sampler_type', u.MaterialSamplerType.SAMPLERTYPE_NORMAL)
            if row == 2:
                mode = (u.MaterialSamplerType.SAMPLERTYPE_MASKS if
                        tex.get_editor_property('compression_settings') == u.TextureCompressionSettings.TC_MASKS
                        else u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
                node.set_editor_property('sampler_type', mode)
            for channel, prop in outputs:
                assert lib.connect_material_property(node, channel, getattr(u.MaterialProperty, 'MP_' + prop))
        lib.recompile_material(mat)
        assert u.EditorAssetLibrary.save_loaded_asset(mat, False)
        u.log('DUTY MATERIAL ' + name)
