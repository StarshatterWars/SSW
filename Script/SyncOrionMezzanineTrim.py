"""Update only the five mezzanine surfaces in the existing live layout asset."""
import json
from pathlib import Path

import unreal as u

root=Path(u.Paths.project_dir())
qa=root/"Saved/OrionLowerDeckQA"
rows=json.loads((qa/"trim.json").read_text())
old={r["label"]:r for r in json.loads((qa/"audit.json").read_text())}
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay")
cells=list(layout.get_editor_property("mesh_groups"))
cube="/Engine/BasicShapes/Cube.Cube"
added=[]
for row in rows:
    source=old[row["label"]]
    center=u.Vector(*((lo+hi)/2 for lo,hi in zip(source["lo"],source["hi"])))
    matches=[]
    for i,group in enumerate(cells):
        mesh=group.get_editor_property("mesh")
        if not mesh or mesh.get_path_name()!=cube or group.get_editor_property("hidden"):
            continue
        for j,t in enumerate(group.get_editor_property("transforms")):
            if (t.translation-center).length() > .25:
                continue
            corners=[t.transform_location(u.Vector(x,y,z))
                     for x in (-50,50) for y in (-50,50) for z in (-50,50)]
            keys=("x","y","z")
            if all(abs(min(getattr(v,k) for v in corners)-source["lo"][n])<.25 and
                   abs(max(getattr(v,k) for v in corners)-source["hi"][n])<.25 for n,k in enumerate(keys)):
                matches.append((i,j))
    if not matches:
        current=[g for g in cells if g.get_editor_property("mesh") and
                 g.get_editor_property("mesh").get_name()==row["asset"]]
        # Large review-map surfaces are built by a separate launch-bay layer.
        # Only replace a confirmed corresponding primitive in the baked mesh groups.
        if not current and row["asset"] in {
            "SM_OrionMezzanineUpperDeck", "SM_OrionMezzaninePortCatwalk", "SM_OrionMezzanineStarboardCatwalk"
        }:
            u.log(f"ORION_MEZZANINE_REVIEW_ONLY {row['label']}")
            continue
        assert len(current)==1,(row["label"],len(current))
        continue
    assert len(matches)==1,(row["label"],matches)
    index,t_index=matches[0]
    original=cells[index]
    translations=list(original.get_editor_property("transforms"))
    translations.pop(t_index)
    original.set_editor_property("transforms",translations)
    mesh=assets.load_asset("/Game/Models/Orion/Decks/MezzanineTrim/"+row["asset"])
    assert mesh,row["asset"]
    replacement=u.OrionLaunchMeshGroup()
    for flag in ("materials","chase_row","alert_lens","walk_collision","hidden","transfer_door"):
        replacement.set_editor_property(flag,original.get_editor_property(flag))
    replacement.set_editor_property("mesh",mesh)
    x,y=row["anchor"]
    replacement.set_editor_property("transforms",[u.Transform(location=u.Vector(x,y,row["z"]))])
    added.append(replacement)
    u.log(f"ORION_MEZZANINE_LIVE_SWAP {row['label']}")
if added:
    layout.set_editor_property("mesh_groups",[g for g in cells if g.get_editor_property("transforms")]+added)
    assert assets.save_loaded_asset(layout,False)
u.log(f"ORION_MEZZANINE_LIVE_SAVED {len(added)} replacements")
