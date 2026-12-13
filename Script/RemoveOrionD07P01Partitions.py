"""Remove the retired D07-P-01 interior partitions from Orion's review and live assets."""
import json
import math
from pathlib import Path

import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
assets = u.EditorAssetLibrary
plan_path = (Path(u.Paths.project_dir()) /
             "ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionDeckPackPlacement.json")
plan = json.loads(plan_path.read_text(encoding="utf-8"))
deck = plan["7"]

# Three unbanded full-height segments only. The corridor side belongs to the spine.
segments = (
    ((-718.0, -15.0), (-718.0, -3.002)),
    ((-736.0, -3.002), (-736.0, -15.0)),
    ((-736.0, -15.0), (-718.0, -15.0)),
)
expected = []
for (x0, y0), (x1, y1) in segments:
    expected.append((u.Vector((x0+x1)*50, (y0+y1)*50, deck["floor"]+deck["height"]/2),
                     u.Vector(math.hypot(x1-x0, y1-y0), .16, deck["height"]/100)))


def match(transform):
    for index, (position, scale) in enumerate(expected):
        if (transform.translation-position).length() < .5 and (transform.scale3d-scale).length() < .005:
            return index
    return None


assert levels.load_level("/Game/ThirdPerson/Maps/OrionCentralCoreReview")
authored = {}
for actor in actors.get_all_level_actors():
    if (str(actor.get_folder_path()) != "Orion installed deck packs/Deck 07"
            or actor.get_actor_label() != "Deck pack wall instances"):
        continue
    panels = actor.get_editor_property("panels")
    matches = []
    for i in range(panels.get_instance_count()):
        index = match(panels.get_instance_transform(i, True))
        if index is not None:
            matches.append((i, index))
    if matches:
        authored[panels] = matches

layout = assets.load_asset("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay")
groups = list(layout.get_editor_property("mesh_groups"))
live_matches = []
for group in groups:
    if not group.get_editor_property("walk_collision"):
        continue
    original = list(group.get_editor_property("transforms"))
    indices = [match(t) for t in original]
    found = [index for index in indices if index is not None]
    if found:
        live_matches.append((group, original, indices, found))

assert sorted(index for matches in authored.values() for _, index in matches) == [0, 1, 2], authored
assert sorted(index for _, _, _, found in live_matches for index in found) == [0, 1, 2], live_matches

removed_segments = {frozenset(segment) for segment in segments}
remaining = [wall for wall in deck["walls"]
             if wall["band"] or wall["lintel"]
             or frozenset(tuple(point) for point in wall["segment"]) not in removed_segments]
assert len(deck["walls"]) - len(remaining) == 3

for panels, matches in authored.items():
    for i, _ in sorted(matches, reverse=True):
        assert panels.remove_instance(i)
    assert all(match(panels.get_instance_transform(i, True)) is None
               for i in range(panels.get_instance_count()))

for group, original, indices, _ in live_matches:
    group.set_editor_property("transforms", [t for t, index in zip(original, indices) if index is None])
layout.set_editor_property("mesh_groups", groups)
assert levels.save_current_level()
assert assets.save_loaded_asset(layout, False)
deck["walls"] = remaining
plan_path.write_text(json.dumps(plan, separators=(",", ":")) + "\n", encoding="utf-8")
u.log("D07_P01_PARTITIONS_REMOVED review=3 live=3 plan=3")
