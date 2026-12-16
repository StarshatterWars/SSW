import unreal

def bake_in_place(animation):
    # The IK transfer puts linear travel on the pelvis, below the locked root.
    # Keep the sway and rotations. Mover is the only source of world travel.
    length = animation.get_play_length()
    frames = round(length * 30)
    assert abs(frames / 30 - length) < .001
    keys = [unreal.AnimationLibrary.get_bone_pose_for_time(
        animation, "pelvis", length * i / frames, False) for i in range(frames + 1)]
    travel = keys[-1].translation - keys[0].translation
    assert travel.length() > 300
    heights = [k.translation.z for k in keys]
    mid = sum(heights) / len(heights)
    # Limit the extra vertical bounce from the two retarget passes.
    limit = 3.0 if "Walk" in animation.get_name() else 3.5 if "Run" in animation.get_name() else 5.2
    scale = min(1., limit / max(.001, max(heights) - min(heights)))
    positions = [unreal.Vector(k.translation.x - travel.x * i / frames,
        k.translation.y - travel.y * i / frames, mid + (k.translation.z - mid) * scale)
        for i, k in enumerate(keys)]
    assert animation.controller.set_bone_track_keys("pelvis", positions,
        [k.rotation for k in keys], [k.scale3d for k in keys], False)
    unreal.log(f"Hyper gait {animation.get_name()} speed {travel.length()/length:.2f} lift {scale:.3f}")


world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
unreal.SystemLibrary.execute_console_command(
    world, "PackageName.RegisterMountPoint /Game/Hyper/ D:/Hyper-GameDev-Suite/Content/Hyper/"
)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
registry = unreal.AssetRegistryHelpers.get_asset_registry()
root = "/Game/Hyper/Locomotion/GASP/Characters/UEFN_Mannequin"
output = "/Game/Orion/Movement/Gaits"
registry.scan_paths_synchronous([root], True)
source = assets.load_asset(root + "/Meshes/SKM_UEFN_Mannequin")
target = assets.load_asset("/Game/Characters/Mannequins/Meshes/SKM_Manny")
assert source and target
source_rig = assets.load_asset(root + "/Rigs/IK_UEFN_Mannequin")
target_rig = assets.load_asset("/Game/Characters/Mannequins/Rigs/IK_Mannequin")
assert source_rig and target_rig
retargeter = unreal.new_object(unreal.IKRetargeter)
rig = unreal.IKRetargeterController.get_controller(retargeter)
side = unreal.RetargetSourceOrTarget
rig.set_ik_rig(side.SOURCE, source_rig)
rig.set_ik_rig(side.TARGET, target_rig)
rig.set_preview_mesh(side.SOURCE, source)
rig.set_preview_mesh(side.TARGET, target)
rig.add_default_ops()
rig.auto_map_chains(unreal.AutoMapChainType.FUZZY, True)

for family, direction in [(g, d) for g in ("Walk", "Run") for d in ("F", "RR", "B", "LL")] + [("Sprint", "F")]:
    original = f"M_Neutral_{family}_Loop_{direction}"
    name = f"AS_Hyper_{family}_{direction}"
    if assets.does_asset_exist(output + "/" + name):
        raise RuntimeError(f"Refusing to replace {name}")
    path = root + "/Animations/" + family + "/" + original
    clip = assets.load_asset(path)
    assert clip, path
    inputs = unreal.IKRetargetBatchOperationInputs()
    for key, value in (
        ("assets_to_retarget", [registry.get_asset_by_object_path(path + "." + original)]),
        ("source_mesh", source), ("target_mesh", target), ("ik_retarget_asset", retargeter),
        ("search", original), ("replace", name), ("target_path", output),
        ("include_referenced_assets", False), ("overwrite_existing_files", False),
    ):
        inputs.set_editor_property(key, value)
    result = unreal.IKRetargetBatchOperation.run_batch_retarget(inputs)
    assert len(result) == 1, result
    animation = result[0].get_asset()
    assert animation.get_editor_property("skeleton") == target.get_editor_property("skeleton")
    # Mover owns translation. The pose clip contributes limb motion only.
    animation.set_editor_property("enable_root_motion", False)
    animation.set_editor_property("force_root_lock", True)
    for notify in unreal.AnimationLibrary.get_animation_notify_events(animation):
        unreal.AnimationLibrary.remove_animation_notify_events_by_name(
            animation, notify.get_editor_property("notify_name")
        )
    bake_in_place(animation)
    assert assets.save_loaded_asset(animation)
    unreal.log(f"Hyper gait {animation.get_path_name()} length {animation.get_play_length()}")
