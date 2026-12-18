"""Run in the UE importer project. Keep new Fab mesh packages out of SSW until validated."""
import unreal as ue
from pathlib import Path
import json

project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir())).resolve()
if not (project / 'importer.uproject').is_file():
    raise RuntimeError('Run only in the staging importer project')
src = project / 'Saved/TerrainScans'
tools = ue.AssetToolsHelpers.get_asset_tools()
report = {}
for scan in sorted(src.glob('*/*.gltf')):
    destination = '/Game/TerrainScans/' + scan.parent.name
    task = ue.AssetImportTask()
    task.filename = str(scan)
    task.destination_path = destination
    task.automated = True
    task.save = True
    task.replace_existing = False
    if not ue.EditorAssetLibrary.does_directory_exist(destination):
        tools.import_asset_tasks([task])
    meshes = []
    for asset in ue.EditorAssetLibrary.list_assets(destination, recursive=True):
        obj = ue.load_asset(asset)
        if isinstance(obj, ue.StaticMesh):
            mats = [slot.get_editor_property('material_interface') for slot in obj.get_editor_property('static_materials')]
            if not mats or not all(mats):
                raise RuntimeError('Unassigned materials ' + asset)
            meshes.append(dict(mesh=obj.get_path_name(), bounds=str(obj.get_bounds()),
                               materials=[m.get_path_name() for m in mats]))
    if not meshes:
        raise RuntimeError('No static mesh under ' + destination)
    report[scan.parent.name] = meshes
if not report:
    raise RuntimeError('No glTF inputs in ' + str(src))
(src / 'Verified.json').write_text(json.dumps(report, indent=2))
ue.log('SSW terrain scan validation ' + str(report))
