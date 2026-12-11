"""Separate the original Alliance small-craft paint from metal and emblems."""
import json
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw

from build_falcon_insignia_tiles import make_emblem


ROOT = Path(__file__).resolve().parents[2]
GENERATED = ROOT / "ArtSource/Generated/ShipPBR"
OUTPUT = GENERATED / "Fleet/AllianceFighters"
SIZE = 4096
# Atlas coordinates are measured against a 450-pixel preview of each source.
HULLS = {
    "Eagle": ("TEX_Eagle_D", "Eagle_D", [(146, 7, 186, 42), (80, 335, 142, 409)]),
    "Stormhawk": ("TEX_STORM_D", "Hull", [(404, 15, 438, 45), (295, 321, 402, 401)]),
    "Thunderbolt": ("TEX_Thunderbolt_D", "M_Thunderbolt", [(92, 38, 146, 91)]),
    # The Zodiac already uses the separate faction plaques added to its hull.
    "Zodiac": ("TEX_Zodiac_D", "Main", []),
}
PAINT_PANELS = {
    "Eagle": [
        [(7,43),(79,14),(166,7),(323,6),(223,32),(128,44)],
        [(347,18),(402,6),(446,2),(447,80),(406,81),(346,64)],
        [(3,90),(74,84),(193,86),(194,128),(76,128),(3,127)],
        [(210,123),(285,36),(321,36),(406,123)],
        [(257,199),(350,189),(380,202),(396,233),(389,253),(365,271),(294,269),(339,252),(348,230),(331,214)],
        [(115,301),(169,282),(201,299)],
        [(35,308),(72,309),(75,436),(37,442)],
        [(80,308),(112,323),(140,338),(140,400),(120,419),(80,441)],
        [(208,330),(251,299),(253,432),(205,423)],
    ],
    "Stormhawk": [
        [(103,26),(124,26),(124,180),(103,180)],
        [(313,2),(447,2),(447,187),(421,187),(421,13),(340,13),(340,92),(313,92)],
        [(165,94),(342,94),(342,187),(165,187)],
        [(312,187),(337,187),(337,261),(420,261),(420,187),(448,187),(448,281),(312,281)],
        [(7,183),(48,184),(48,435),(8,435)],
        [(57,201),(110,219),(110,340),(60,371)],
        [(165,278),(446,278),(446,287),(165,289)],
        [(228,348),(270,329),(421,329),(449,346),(449,389),(228,389)],
        [(73,426),(106,400),(275,400),(286,429)],
    ],
    "Thunderbolt": [
        [(40,128),(203,126),(221,153),(249,181),(44,181)],
        [(223,127),(420,127),(425,175),(398,198),(254,183)],
        [(182,217),(329,215),(340,246),(339,316),(181,316)],
        [(341,207),(450,171),(449,447),(364,447),(363,342),(353,294)],
        [(3,338),(92,309),(224,309),(248,444),(4,448)],
    ],
    "Zodiac": [
        [(1,223),(5,166),(111,128),(111,10),(157,10),(157,164)],
        [(353,1),(404,1),(404,23),(353,23)],
        [(171,80),(353,80),(354,39),(404,40),(404,80),(435,80),(435,109),(388,109),
         (388,133),(391,177),(363,156),(296,139),(271,125),(222,117),(171,116)],
        [(170,205),(231,205),(232,137),(254,138),(255,205),(438,205),(438,243),(170,243)],
    ],
}


def build_hull(ship, texture, material, badge_rects):
    source = GENERATED / "Models" / ship / (texture + ".png")
    image = Image.open(source).convert("RGB").resize((SIZE, SIZE), Image.Resampling.LANCZOS)
    rgb = np.array(image)
    badges = {}
    for index, rect in enumerate(badge_rects, 1):
        left, top, right, bottom = [round(value * SIZE / 450) for value in rect]
        name = f"T_{ship}_Insignia{index}"
        footprint = (left, top, right, bottom)
        box = (max(left - 12, 0), max(top - 12, 0), min(right + 12, SIZE), min(bottom + 12, SIZE))
        make_emblem(box, footprint).save(OUTPUT / (name + ".png"))
        badges[name] = box

        # Clean the old stamp at preview scale so its rough edges cannot bleed
        # through the high-resolution transparent crest.
        x0, y0, x1, y1 = box
        patch = rgb[y0:y1, x0:x1]
        reduced = cv2.resize(patch, None, fx=.25, fy=.25, interpolation=cv2.INTER_AREA)
        gray = cv2.cvtColor(reduced, cv2.COLOR_RGB2GRAY)
        local_tone = cv2.GaussianBlur(gray, (0, 0), 4)
        ink = (gray > local_tone.astype(np.float32) + 12) & (gray > 65)
        outline = cv2.dilate(ink.astype(np.uint8), np.ones((3, 3), np.uint8))
        cleaned = cv2.inpaint(reduced, outline, 4, cv2.INPAINT_TELEA)
        correction = cleaned.astype(np.float32) - reduced
        corrected = patch + cv2.resize(correction, (patch.shape[1], patch.shape[0]))
        rgb[y0:y1, x0:x1] = np.uint8(np.clip(corrected, 0, 255))

    red, green, blue = (rgb[:, :, channel].astype(np.float32) for channel in range(3))
    luminance = .2126 * red + .7152 * green + .0722 * blue
    # Keep topology of the original military panels, with continuous painted surfaces.
    mask = Image.new("L", (SIZE * 2, SIZE * 2))
    draw = ImageDraw.Draw(mask)
    for panel in PAINT_PANELS[ship]:
        draw.polygon([(round(x * SIZE * 2 / 450), round(y * SIZE * 2 / 450)) for x, y in panel], fill=255)
    coverage = np.array(mask.resize((SIZE, SIZE), Image.Resampling.LANCZOS))
    atlas = Image.fromarray(np.uint8(np.dstack((luminance, luminance, luminance, coverage))))
    atlas_name = f"T_{ship}_AlloyAndPaintMask"
    atlas.save(OUTPUT / (atlas_name + ".png"))
    return {"material": f"/Game/Models/{ship}/{material}", "atlas": atlas_name, "badges": badges}


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    manifest = {ship: build_hull(ship, *inputs) for ship, inputs in HULLS.items()}
    (OUTPUT / "FighterLiveries.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
