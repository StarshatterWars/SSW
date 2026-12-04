from pathlib import Path
import unreal

ROOT = Path(unreal.Paths.project_dir())
PACKAGE = '/Game/Models/Orion/LaunchBay/Markings'
SOURCE = ROOT / 'ArtSource/Assets/Orion/Decks/LaunchLift'


def import_proxima_decals():
    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    editor = unreal.MaterialEditingLibrary
    materials = {}
    for source, name in (('CautionBand','CautionBand'), ('DonotEnter','DoNotEnter')):
        material_path = f'{PACKAGE}/M_Proxima{name}'
        if assets.does_asset_exist(material_path):
            materials[name] = assets.load_asset(material_path)
            continue

        texture_name = f'Proxima_T_{source}'
        texture_path = f'{PACKAGE}/{texture_name}'
        if not assets.does_asset_exist(texture_path):
            transfer = unreal.AssetImportTask()
            transfer.set_editor_property('filename', str(SOURCE/f'Proxima_T_{source}.png'))
            transfer.set_editor_property('destination_path',PACKAGE)
            transfer.set_editor_property('destination_name',texture_name)
            transfer.set_editor_property('automated',True)
            transfer.set_editor_property('save',True)
            tools.import_asset_tasks([transfer])
        texture = assets.load_asset(texture_path)
        assert isinstance(texture, unreal.Texture2D), texture_path

        material = tools.create_asset(f'M_Proxima{name}', PACKAGE, unreal.Material, unreal.MaterialFactoryNew())
        assert material, material_path
        material.set_editor_property('material_domain', unreal.MaterialDomain.MD_DEFERRED_DECAL)
        material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        sample = editor.create_material_expression(material, unreal.MaterialExpressionTextureSample, -340, 0)
        sample.set_editor_property('texture', texture)
        assert editor.connect_material_property(sample, 'RGB', unreal.MaterialProperty.MP_BASE_COLOR)
        assert editor.connect_material_property(sample, 'A', unreal.MaterialProperty.MP_OPACITY)
        editor.recompile_material(material)
        assert assets.save_loaded_asset(material, False)
        materials[name] = material
    return materials
