"""Read-only UnrealEditor-Cmd -run=pythonscript inventory for SSW."""
from collections import Counter
import hashlib
import json
from pathlib import Path
import unreal as ue

base = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir())).resolve()
if not (base / "StarshatterWars.uproject").is_file():
    raise RuntimeError("Run in SSW")
donor = Path("D:/Hyper-GameDev-Suite/Content/Hyper")
registry = ue.AssetRegistryHelpers.get_asset_registry()
registry.search_all_assets(True)
options = ue.AssetRegistryDependencyOptions(
    include_soft_package_references=True, include_hard_package_references=True)
assets = registry.get_assets_by_path("/Game/Hyper", recursive=True)
if not assets:
    raise RuntimeError("No Hyper content found")
stats = Counter(str(a.asset_class_path.asset_name) for a in assets)
issues = []
graphs = {}
for asset in assets:
    kind = str(asset.asset_class_path.asset_name)
    package = str(asset.package_name)
    if "Blueprint" in kind or kind in ("UserDefinedEnum", "UserDefinedStruct"):
        issues.append(package)
    if kind == "PCGGraph":
        graphs[package] = sorted(str(p) for p in registry.get_referencers(package, options) or [])

files = {}
for path in donor.rglob("*.uasset"):
    files.setdefault(path.stem.lower(), []).append(path)
matches = {}
for module, kind in (("Engine","Blueprint"), ("Engine","AnimBlueprint"), ("UMGEditor","WidgetBlueprint")):
    for asset in registry.get_assets_by_class(ue.TopLevelAssetPath("/Script/" + module, kind), True):
        package = str(asset.package_name)
        if not package.startswith("/Game/"):
            continue
        if package.startswith("/Game/Orion/Movement/Gaits/"):
            issues.append(package)
        candidates = files.get(str(asset.asset_name).lower())
        if not candidates:
            continue
        deps = sorted(str(p) for p in registry.get_dependencies(package, options) or [])
        local = base / "Content" / (package[6:] + ".uasset")
        identical = local.is_file() and any(
            hashlib.sha256(local.read_bytes()).digest() == hashlib.sha256(p.read_bytes()).digest()
            for p in candidates)
        matches[package] = dict(identical=identical, dependencies=deps)
        if identical or any(p.startswith("/Game/Hyper/") for p in deps):
            issues.append(package)
report = dict(stats=stats, donor_scanned=bool(files), same_names=matches,
              graph_referencers=graphs, review=sorted(set(issues)))
(base / "Saved/HyperAudit.json").write_text(json.dumps(report, indent=2))
ue.log("HYPERAUDIT " + str(stats) + " name matches " + str(len(matches)))
if issues or not files:
    raise RuntimeError("Check donor path and review Saved/HyperAudit.json")
