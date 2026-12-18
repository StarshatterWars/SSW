"""Run via importer UnrealEditor-Cmd -run=pythonscript -script=<absolute path>."""
import json
from pathlib import Path


def bake(project, export=None):
    rows = []
    for biome in ("Aquatic", "Desert", "Forest", "Tundra"):
        path = project / "Saved" / ("Weather" + biome + ".json")
        if export:
            export("/Game/Hyper/Core/WeatherManager/Datamodel/DataTables/DT_" +
                   biome + "Transitions", path)
        table = json.loads(path.read_text(encoding="utf-8-sig"))
        if not table or len({row["Name"] for row in table}) != len(table):
            raise ValueError("Missing or duplicate rows in " + biome)
        for row in table:
            if set(row) != {"Name", "FromState", "ToState", "Probability", "SeasonParam"}:
                raise ValueError("Unexpected transition schema in " + biome)
            if not 0 <= row["Probability"] <= 1 or not row["SeasonParam"]:
                raise ValueError("Invalid transition in " + biome)
            rows.append(dict(Biome=biome, **row))
    dest = Path(__file__).resolve().parents[1] / "Content/GameData/Galaxy/hyper_weather.json"
    dest.write_text(json.dumps(rows, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    import unreal as ue
    project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir())).resolve()
    if not (project / "importer.uproject").is_file():
        raise RuntimeError("Run this script in the importer project")

    def export_table(package, path):
        asset = ue.load_asset(package)
        if not asset or not ue.DataTableFunctionLibrary.export_data_table_to_json_file(asset, str(path)):
            raise RuntimeError("Cannot export " + package)

    bake(project, export_table)
