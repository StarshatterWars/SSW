"""Import the mastered ISN logo and short bumper for live cutscenes."""
from pathlib import Path

import unreal


ROOT = Path(unreal.Paths.project_dir()).resolve()


def import_asset(source, destination, name):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", str(ROOT / source))
    task.set_editor_property("destination_path", destination)
    task.set_editor_property("destination_name", name)
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = unreal.EditorAssetLibrary.load_asset(f"{destination}/{name}")
    if not asset:
        raise RuntimeError(f"Missing imported asset {destination}/{name}")
    return asset


ident = import_asset("ArtSource/CAMPAIGNS/02/News-Transparent.png", "/Game/UI/Campaigns/ISN", "T_ISNIdent")
ident.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_EDITOR_ICON)
ident.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
ident.set_editor_property("never_stream", True)
audio = import_asset("ArtSource/Audio/ISN-Bumper-Short-On-Beat.wav", "/Game/Audio/Cutscenes", "ISN_Bumper_Short")
for asset in (ident, audio):
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Failed to save {asset.get_path_name()}")
