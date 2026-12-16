"""Run in the Proxima III editor or a temporary donor project. Exports geometry only."""
import unreal as u,json
from pathlib import Path
repo=Path(__file__).resolve().parents[1]
root=repo/'Saved/OrionDonor'
root.mkdir(exist_ok=True,parents=True)
manifest=repo/'ArtSource/GameFBX/OrionEquipment/MachineShop/donors.json'
for path in json.loads(manifest.read_text())['source']:
    m=u.load_asset(path)
    assert m,path
    task=u.AssetExportTask()
    task.object=m
    task.filename=str(root/(m.get_name()+'.fbx'))
    task.automated=True
    task.prompt=False
    task.replace_identical=True
    task.exporter=u.StaticMeshExporterFBX()
    opts=u.FbxExportOption()
    opts.set_editor_properties(dict(collision=False,level_of_detail=False,ascii=False))
    task.options=opts
    assert u.Exporter.run_asset_export_task(task),path
    u.log('PROX '+str((m.get_name(),m.get_bounds().box_extent,len(m.static_materials))))
