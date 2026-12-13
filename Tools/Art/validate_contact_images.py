"""Check the offline contact art and catalog before running Starshatter.HUD.ContactImageCoverage."""
import json
from pathlib import Path

from PIL import Image, ImageChops


ROOT = Path(__file__).resolve().parents[2]
ART = ROOT / "ArtSource/UI/Contact"
CONTENT = ROOT / "Content"


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def validate():
    metadata = read(ART / "Contacts.json")
    meshes = read(ART / "Meshes.json")
    ships = read(CONTENT / "GameData/Ships/ships.json")
    sites = read(CONTENT / "GameData/Production/facilities.json")
    errors = []
    if set(metadata["shipRows"]) != {ship["Row"] for ship in ships}:
        errors.append("Ship catalog and Contacts.json are out of sync")
    if metadata["facilityProfiles"] != {s["Name"]: s["ServiceProfile"] for s in sites}:
        errors.append("Facility catalog and Contacts.json are out of sync")
    for group in ("shipRows", "facilityProfiles"):
        for name, key in metadata[group].items():
            if key not in meshes:
                errors.append(f"{name} has no capture for {key}")
    if metadata["projection"] != "Orthographic" or metadata["pitchDegrees"] != -90:
        errors.append("Expected a top-down orthographic camera")
    for base_key, model in meshes.items():
        if model.startswith("/Game/") and not (CONTENT / model[6:]).with_suffix(".uasset").is_file():
            errors.append(f"{base_key} source mesh is missing at {model}")
        for prefix in ("", "List_"):
            key = prefix + base_key
            if not (CONTENT / metadata["runtimeFolder"].removeprefix("/Game/") / (key + ".uasset")).is_file():
                errors.append(f"{key} is missing its Unreal texture")
            try:
                with Image.open(ART / (key + ".png")) as icon:
                    if icon.mode != "RGBA" or icon.size != (256, 256):
                        errors.append(f"{key} should be a 256x256 RGBA texture")
                        continue
                    red, green, blue, alpha = icon.split()
                    if any(ImageChops.difference(red, channel).getbbox() for channel in (green, blue)):
                        errors.append(f"{key} contains baked color")
                    if prefix:
                        mask = alpha.point(lambda x: 255 if x >= 204 else 0)
                        levels = red.histogram(mask)
                        if sum(bool(n) for n in levels) < 32:
                            errors.append(f"{key} lacks grayscale detail")
                    bounds = alpha.getbbox()
                    if not bounds or min(bounds[0], bounds[1], 256-bounds[2], 256-bounds[3]) < 4:
                        errors.append(f"{key} is blank or too close to the capture edge")
                    size = 64 if prefix else 32
                    if alpha.resize((size, size), Image.Resampling.LANCZOS).getextrema()[1] < 75:
                        errors.append(f"{key} loses too much coverage at contact-list size")
            except OSError as exc:
                errors.append(str(exc))
    if errors:
        raise SystemExit("\n".join(errors))
    print(f"Verified {len(meshes)} icon pairs, {len(ships)} ship rows and {len(sites)} facilities.")


if __name__ == "__main__":
    validate()
