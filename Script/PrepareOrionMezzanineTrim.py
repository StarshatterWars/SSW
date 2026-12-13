"""Trim five coplanar mezzanine surfaces against the surveyed Deck 11 slab."""
import json
from pathlib import Path

from shapely import constrained_delaunay_triangles
from shapely.geometry import Polygon, box
from shapely.geometry.polygon import orient
from shapely.ops import unary_union

ROOT = Path(__file__).resolve().parents[1]
qa = ROOT / "Saved/OrionLowerDeckQA"
audit = {row["label"]: row for row in json.loads((qa / "audit.json").read_text())}
source = ROOT / "Saved/Automation/OrionDeckHullSpanReviewTopology.json"
slab = json.loads(source.read_text())["11"]
coverage = unary_union([Polygon(triangle) for piece in slab["pieces"]
                        for triangle in piece["triangles"]])
meshes = []
for asset, label in (
    ("UpperDeck", "Launch bulkhead /  upper deck"),
    ("PortCatwalk", "Orion window decks / PORT catwalk deck"),
    ("StarboardCatwalk", "Orion window decks / STARBOARD catwalk deck"),
    ("PortLiftBypass", "Port lift bypass floor finish"),
    ("StarboardLiftBypass", "Starboard lift bypass floor finish"),
):
    row = audit[label]
    original = box(*row["lo"][:2], *row["hi"][:2])
    outline = original.difference(coverage)
    assert outline.intersection(coverage).area < .001
    assert abs(outline.union(original.intersection(coverage)).area-original.area) < .001
    coverage = coverage.union(original)
    parts = [outline] if outline.geom_type == "Polygon" else list(outline.geoms)
    polygons = [orient(p,sign=1) for p in parts if isinstance(p,Polygon) and p.area > .0001]
    triangles = [list(t.exterior.coords)[:-1] for p in polygons
                 for t in constrained_delaunay_triangles(p).geoms]
    assert triangles
    assert abs(sum(Polygon(t).area for t in triangles)-outline.area)<.001
    meshes.append(dict(asset=f"SM_OrionMezzanine{asset}", label=label, triangles=triangles,
                       z=slab["z_cm"], thickness=row["hi"][2]-row["lo"][2],
                       anchor=[(row["lo"][i]+row["hi"][i])/2 for i in range(2)],
                       perimeter=[[list(r.coords) for r in [p.exterior, *p.interiors]] for p in polygons]))
    print(f"{asset}: retained {outline.area/10000:.2f} m2; removed {(original.area-outline.area)/10000:.2f} m2")
(qa / "trim.json").write_text(json.dumps(meshes,indent=2))
