import unreal as u, json
from pathlib import Path

root = Path(u.Paths.project_saved_dir()) / "OrionQA"
data = json.loads((root / "kitAdjust.json").read_text())
a = u.get_editor_subsystem(u.EditorAssetSubsystem)
assert set(data) == {
    f"{r}_OrionLadder_{d}_{p}"
    for r in ("MM", "MH")
    for d in ("Up", "Down")
    for p in ("Enter", "Loop", "Exit")
}
for name, changes in data.items():
    dest = "/Game/OrionWardrobe/Animation/Ladder/" + name
    clip = a.load_asset(dest)
    assert set(changes) == {"upperarm_l", "upperarm_r", "hand_l", "hand_r", "pelvis"}
    assert all(
        len(t) == clip.get_editor_property("data_model_interface").get_number_of_keys()
        for t in changes.values()
    )
    ctrl = clip.get_editor_property("controller")
    assert ctrl
    # The sampled arm tracks are in evaluated space. AnimationRelative
    # adds a reference-skeleton offset on playback. Measure it per bone
    # and validate every key before saving. Pelvis height is deliberately
    # authored in mannequin space so its offset scales with the pilot.
    offsets = {}
    for attempt in range(2):
        ctrl.open_bracket(
            "Fit ladder arm reach and remove duplicated pelvis travel", False
        )
        try:
            for bone, track in changes.items():
                offset = offsets.get(bone, u.Vector(0, 0, 0))
                pos = [u.Vector(*r[:3]) - offset for r in track]
                quats = [u.Quat(*r[3:]) for r in track]
                scales = [u.Vector(1.0, 1.0, 1.0) for r in track]
                assert ctrl.set_bone_track_keys(bone, pos, quats, scales, False), bone
        finally:
            ctrl.close_bracket(False)
        for bone, track in changes.items():
            if bone == "pelvis":
                continue
            for i, row in enumerate(track):
                t = i * clip.get_play_length() / (len(track) - 1)
                pose = u.AnimationLibrary.get_bone_pose_for_time(clip, bone, t, False)
                delta = pose.translation - u.Vector(*row[:3])
                if (
                    not attempt
                    and not i
                    and max(abs(delta.x), abs(delta.y), abs(delta.z)) > 0.001
                ):
                    offsets[bone] = delta
                if not attempt and bone in offsets:
                    delta = delta - offsets[bone]
                assert max(abs(delta.x), abs(delta.y), abs(delta.z)) < 0.01, (
                    name,
                    bone,
                    i,
                    delta,
                )
        if not offsets:
            break
    assert a.save_loaded_asset(clip, False)
    u.log("MH_SAMPLED fitted " + name)
