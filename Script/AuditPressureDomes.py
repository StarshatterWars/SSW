"""Run as an SSW Unreal Python commandlet to validate the Hell's Kitchen roster."""
from collections import Counter
from pathlib import Path
import json
import unreal as ue


def units(data):
    if isinstance(data, dict):
        if data.get("UnitRegion") == "Hell's Kitchen":
            yield data["UnitDesign"]
        for child in data.values():
            yield from units(child)
    elif isinstance(data, list):
        for child in data:
            yield from units(child)


root = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_content_dir()))
roster = json.loads((root/"GameData/Campaigns/OOB/Hegemony.json").read_text(encoding="utf-8-sig"))
counts = Counter(units(roster))
registry = ue.AssetRegistryHelpers.get_asset_registry()
registry.search_all_assets(True)
options = ue.AssetRegistryDependencyOptions(include_hard_package_references=True,
                                            include_soft_package_references=True)
for design, variant in (("BioDome","Habitat"), ("BioDome2","Utility")):
    package = "/Game/Assets/Ground/" + design + "/BP_" + design
    path = "/Game/Assets/Ground/Ganymede/SM_Ganymede" + variant
    assert counts[design] and ue.load_asset(package), design
    assert path in map(str, registry.get_dependencies(package, options)), package
    mesh = ue.load_asset(path)
    assert mesh and mesh.get_num_lods() > 0 and mesh.get_bounds().box_extent.z > 0, path
    assert mesh.get_editor_property("static_materials") and all(slot.get_editor_property("material_interface") for slot in mesh.get_editor_property("static_materials")), path
    ue.log("PRESSURE_DOME " + str((design, counts[design], path, len(mesh.get_editor_property("static_materials")))))
ue.log("PRESSURE_DOME roster " + str(counts))
