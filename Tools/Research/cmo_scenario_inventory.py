"""Read-only CMO scenario inventory. Parse metadata only. Never run Lua or the game."""
import argparse
from collections import Counter
from pathlib import Path
import json
import re
import xml.etree.ElementTree as ET


def campaign(folder):
    manifest, = folder.glob("*.campaign")
    root = ET.parse(manifest).getroot()
    scores = [int(item.findtext("PassScore")) for item in root.iter("Scenario")]
    tags, units, timers = Counter(), set(), []
    files = sorted(folder.glob("*.ini"))
    for path in files:
        tree = ET.parse(path).getroot()
        if tree.tag != "ScenarioUnits":
            raise ValueError(f"Unexpected root in {path.name}")
        units.update(node.tag for node in tree if node.tag.startswith("Unit_"))
        tags.update(node.tag.split("_", 1)[0] for node in tree.iter())
        for node in tree.iter("CustomOODA"):
            timers.append({"file": path.name, "fields": [c.tag for c in node]})
    keys = "Unit Mag Mount WeaponRecAdd WeaponEdit SensorActive SetFuel CargoAdd CustomOODA"
    return dict(scenarios=len(scores), scenarios_on_disk=len(list(folder.glob("*.scen"))),
                attachments=len(root.findall(".//Attachment")), score_range=[min(scores), max(scores)],
                overrides=len(files), unique_unit_keys=len(units), timers=timers,
                counts={k: tags[k] for k in keys.split()})


def inventory(root):
    scripts = list((root / "QuickBattle").rglob("Script.lua"))
    if not scripts:
        raise ValueError("Missing QuickBattle scripts")
    names = "SetWeather AssignUnitToMission SetEMCON GetLoadout GetDoctrineWRA SetDoctrineWRA".split()
    counts = Counter()
    for path in scripts:
        source = path.read_text(encoding="utf-8-sig", errors="replace")
        # Lexical signal only. Includes comments and unexecuted branches.
        calls = {call.lower() for call in re.findall(r"ScenEdit_(\w+)\s*\(", source, re.I)}
        counts.update(calls)
    return {"scripts": len(scripts), "mentions": {key: counts[key.lower()] for key in names},
            **{name: campaign(root / "Scenarios" / name) for name in ("Northern Inferno", "Red Tide")}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    print(json.dumps(inventory(parser.parse_args().root), indent=2))
