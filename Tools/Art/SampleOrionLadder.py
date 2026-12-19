import unreal as u, json
from pathlib import Path

a = u.get_editor_subsystem(u.EditorAssetSubsystem)
out = Path(u.Paths.project_saved_dir()) / "OrionQA"
out.mkdir(parents=True, exist_ok=True)
data = {}
for prefix in ["MH", "MM"]:
    for direction in ["Up", "Down"]:
        for n in ["Enter", "Loop", "Exit"]:
            key = f"{prefix}_OrionLadder_{direction}_{n}"
            clip = a.load_asset("/Game/OrionWardrobe/Animation/Ladder/" + key)
            bones = (
                ["root", "pelvis"]
                + [f"spine_0{i}" for i in range(1, 6)]
                + ["neck_01", "neck_02", "head"]
                + [
                    b + "_" + s
                    for s in "lr"
                    for b in ("clavicle", "upperarm", "lowerarm", "hand")
                ]
            )
            rows = []
            length = clip.get_play_length()
            frames = round(length * 30)
            assert (
                frames + 1
                == clip.get_editor_property("data_model_interface").get_number_of_keys()
            )
            for i in range(frames + 1):
                row = {}
                for b in bones:
                    t = u.AnimationLibrary.get_bone_pose_for_time(
                        clip, b, i * length / frames, False
                    )
                    p = t.translation
                    q = t.rotation
                    row[b] = [p.x, p.y, p.z, q.x, q.y, q.z, q.w]
                rows.append(row)
            assert (
                abs(rows[-1]["pelvis"][2] - rows[0]["pelvis"][2]) > 5
            ), "Sample only freshly retargeted source clips"
            data[key] = rows
            u.log("MH_SAMPLED " + key + " " + str(frames))
(out / "kitPose.json").write_text(json.dumps(data))
