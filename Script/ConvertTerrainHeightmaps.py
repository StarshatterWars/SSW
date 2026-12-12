"""Convert authored terrain and apron PCX red channels to 16-bit Unreal heightmaps."""

import argparse
import json
from pathlib import Path
import re
from PIL import Image


def source_path(galaxy, value):
    relative = Path(value)
    path = galaxy / relative
    if not path.is_file() and not relative.parts[0].endswith(" System"):
        path = galaxy / (relative.parts[0] + " System") / Path(*relative.parts[1:])
    if not path.is_file():
        raise FileNotFoundError(path)
    return path


def convert(source, target):
    with Image.open(source) as image:
        red = image.convert("RGB").getchannel("R")
        values = [sample * 257 for sample in red.get_flattened_data()]
        height = Image.new("I;16", red.size)
        height.putdata(values)
        height.save(target)
    with Image.open(target) as saved:
        if saved.size != red.size or list(saved.get_flattened_data()) != values:
            raise ValueError(f"Height sample round-trip mismatch in {target}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--galaxy", type=Path,
                        default=Path(__file__).resolve().parents[1] / "Content/GameData/Galaxy")
    args = parser.parse_args()
    catalog = args.galaxy / "terrain_regions.json"
    original = catalog.read_bytes()
    rows = json.loads(original)["regions"]
    output = args.galaxy / "Heightmaps"
    output.mkdir(exist_ok=True)
    mapping = {}
    for row in rows:
        for field in ("patch", "apron"):
            value = row[field]
            if value in mapping or not value.lower().endswith(".pcx"):
                continue
            source = source_path(args.galaxy, value)
            suffix = "_Apron" if field == "apron" else ""
            filename = source.parent.name + suffix + ".png"
            target = output / filename
            if f"Heightmaps/{filename}" in mapping.values():
                raise ValueError(f"Two heightmaps share the same output path {target}")
            convert(source, target)
            mapping[value] = f"Heightmaps/{filename}"
    updated = re.sub(rb'("(?:patch|apron)"\s*:\s*)"([^"]+)"',
                     lambda match: match[1] + json.dumps(mapping.get(match[2].decode(), match[2].decode())).encode(),
                     original)
    if updated != original:
        catalog.write_bytes(updated)
    print(f"Verified {len(mapping)} conversions and {len(rows)} terrain catalog rows")


if __name__ == "__main__":
    main()
