"""Run with UnrealEditor-Cmd -run=pythonscript after changing Hyper's basic PCG graph."""
from pathlib import Path
import unreal as ue

# Spherical sector edge in metres and candidate budget. Hyper's raw landscape
# densities are too expensive across a planetary flight streaming ring.
budgets = {
    "StaticMeshSpawner_6": (48, 18),
    "StaticMeshSpawner_8": (100, 115),
    "StaticMeshSpawner_10": (42, 14),
    "StaticMeshSpawner_12": (380, 164),
    "StaticMeshSpawner_20": (75, 185),
}
graph = ue.load_asset("/Game/Hyper/Environment_Building/Forest/BasicPCGForest/PCG_Forest_Example")
selectors = {}
for node in graph.get_editor_property("nodes"):
    settings = node.get_settings()
    if not isinstance(settings, ue.PCGStaticMeshSpawnerSettings):
        continue
    entries = settings.get_editor_property("mesh_selector_parameters").get_editor_property("mesh_entries")
    if len(entries) != 1:
        raise ValueError("Review weighted mesh selection on " + node.get_name())
    mesh = entries[0].get_editor_property("descriptor").get_editor_property("static_mesh")
    if not isinstance(mesh, ue.StaticMesh):
        raise ValueError("Missing mesh on " + node.get_name())
    selectors[node.get_name()] = mesh.get_path_name()
if selectors.keys() != budgets.keys():
    raise ValueError("Review the new graph spawners before baking " + str(selectors))
output = Path(ue.Paths.project_dir()) / "Source/StarshatterWars/Hyper/HyperForestLayers.inl"
generated = "".join('    {TEXT("%s"),%d.f,%d.f},\n' % (selectors[key], *budget)
                          for key, budget in budgets.items())
if not output.exists() or output.read_text() != generated:
    output.write_text(generated, encoding="utf-8")
ue.log("Baked Hyper PCG mesh selectors " + str(selectors))
