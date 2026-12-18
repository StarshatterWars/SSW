"""Export the current Unreal assemblies before running OrionTowSplit in Blender."""
from pathlib import Path
import unreal as u
for name in ['Orion/Equipment/Logistics/SM_OrionAircraftTug','LandingGear/NoseGear','LandingGear/LeftGear','LandingGear/RightGear']:
    t=u.AssetExportTask()
    t.object=u.load_asset('/Game/Models/'+name)
    t.filename=str(Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir()))/(name.split('/')[-1]+'.fbx'))
    t.automated=True
    t.prompt=False
    t.replace_identical=True
    t.options=u.FbxExportOption()
    t.options.set_editor_property('collision',False)
    t.options.set_editor_property('level_of_detail',False)
    assert u.Exporter.run_asset_export_task(t)
