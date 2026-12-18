"""Run after BakePlanetClimates.py and before SSWDesignIngestion -WriteWorldTables."""
import argparse
from collections import Counter
import json
import re
from ListOrbitalDays import DATA


def profile(key, climate):
    code = climate["planetClass"]
    if key == ("Janus", "Janek"):
        return "Janek"
    if key in {("Trocanther", "Volante"), ("Nephrys", "Nergal")}:
        return "Volcanic"
    if code == "J":
        return "GasGiant"
    if code in {"M", "L"}:
        return "Temperate"
    if code == "P" or (code == "K" and "Tundra" in climate["biomes"]):
        return "Ice"
    if code in {"K", "D", "H", "N"}:
        return "Barren"
    raise ValueError(f"No WorldScape profile for {key} class {code}")


def bake(check):
    catalog = DATA / "galaxy.json"
    raw = catalog.read_bytes().decode("utf-8")
    data = json.loads(raw)
    climate = {(r["system"], r["body"]):r for r in
               json.loads((DATA / "planet_biomes.json").read_text())["bodies"]}
    counts = Counter()
    fields = {"planetType": [], "worldScapeProfile": []}

    def visit(system, body):
        key = system, body["name"]
        target = profile(key, climate[key])
        visual = "Terran" if target in {"Temperate", "Janek"} else target
        counts[target] += 1
        body["planetType"] = visual
        fields["planetType"].append(visual)
        for moon in body.get("moon", []):
            visit(system, moon)
        body["worldScapeProfile"] = target
        fields["worldScapeProfile"].append(target)

    for system in data["systems"]:
        for star in system["stellar"]:
            for planet in star["planet"]:
                visit(system["name"], planet)

    # Preserve the UE serializer's original numeric precision and formatting.
    output = raw
    for field, values in fields.items():
        sequence = iter(values)
        output, n = re.subn(r'("' + field + r'"\s*:\s*)"[^"]*"',
                            lambda m: m[1] + json.dumps(next(sequence)), output)
        if n != len(values):
            raise ValueError("Unexpected number of " + field + " fields")
    if json.loads(output) != data:
        raise ValueError("Unexpected catalog nesting. No file written.")
    if raw != output:
        if check:
            raise ValueError("Outdated WorldScape profiles")
        catalog.write_bytes(output.encode("utf-8"))
    print(sum(counts.values()), "bodies", dict(counts))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    bake(parser.parse_args().check)
