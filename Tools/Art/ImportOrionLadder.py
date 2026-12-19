import unreal as u
from pathlib import Path
root="/Game/Traversal_Climb_Animation"
donor=Path("D:/GameDev/Unreal/importer/Content/Traversal_Climb_Animation")
world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
u.SystemLibrary.execute_console_command(world, f"PackageName.RegisterMountPoint {root}/ {donor.as_posix()}/")
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
reg=u.AssetRegistryHelpers.get_asset_registry()
reg.scan_paths_synchronous([root],True)
def report(clip):
    length=clip.get_play_length()
    def sample(bone,t):
        v=u.AnimationLibrary.get_bone_pose_for_time(clip,bone,t,False).translation
        return tuple(round(a,1) for a in (v.x,v.y,v.z))
    u.log(f"LADDER_DATA {clip.get_name()} {length:.3f} {[(sample('root',t),sample('pelvis',t)) for t in (0.,length)]}")
source=assets.load_asset(root+"/Demo/Characters/Mannequins/Meshes/SKM_Manny_Simple")
assert source
clips={}
for file in sorted((donor/"Animations/Ladder").rglob("*.uasset")):
    path=root+"/"+file.relative_to(donor).with_suffix("").as_posix()
    clip=assets.load_asset(path)
    assert clip and clip.get_editor_property("skeleton")==source.get_editor_property("skeleton"),path

    clips[clip.get_name()]=clip

manny=assets.load_asset("/Game/Characters/Mannequins/Meshes/SKM_Manny")
pilot=assets.load_asset("/Game/OrionWardrobe/Assembled/MH_OrionPilot/Body/SKM_MH_OrionPilot_BodyMesh")
rtg=assets.load_asset("/Game/OrionWardrobe/Animation/RTG_OrionMannyToPilot")
assert manny and pilot and rtg
rig=u.new_object(u.IKRetargeter)
ctl=u.IKRetargeterController.get_controller(rig)
ik=assets.load_asset("/Game/Characters/Mannequins/Rigs/IK_Mannequin")
for side,mesh in [(u.RetargetSourceOrTarget.SOURCE,source),(u.RetargetSourceOrTarget.TARGET,manny)]:
    ctl.set_ik_rig(side,ik)
    ctl.set_preview_mesh(side,mesh)
ctl.add_default_ops()
ctl.auto_map_chains(u.AutoMapChainType.FUZZY,True)
out="/Game/OrionWardrobe/Animation/Ladder"
names=[f"AS_Ladder1_{d}_{s}" for d in ("Up","Down") for s in ("Enter","Loop","Exit")]
for prefix,target,retarget in [("MM",manny,rig),("MH",pilot,rtg)]:
    inputs=u.IKRetargetBatchOperationInputs()
    data=[reg.get_asset_by_object_path(clips[x].get_path_name()) for x in names]
    for key,val in dict(assets_to_retarget=data,source_mesh=source,target_mesh=target,ik_retarget_asset=retarget,
        search="AS_Ladder1",replace=prefix+"_OrionLadder",target_path=out,include_referenced_assets=False,overwrite_existing_files=False).items():
        inputs.set_editor_property(key,val)
    assert not any(assets.does_asset_exist(out+"/"+n.replace("AS_Ladder1",prefix+"_OrionLadder")) for n in names)
    batch=u.IKRetargetBatchOperation.run_batch_retarget(inputs)
    assert len(batch)==6,len(batch)
    for result in batch:
        anim=result.get_asset()
        assert anim.get_editor_property("skeleton")==target.get_editor_property("skeleton")
        anim.set_editor_property("enable_root_motion",False)
        anim.set_editor_property("force_root_lock",True)
        assert assets.save_loaded_asset(anim,False)
        report(anim)
        u.log("LADDER_OK "+anim.get_path_name())

for n in names:
    src=clips[n]
    dest=assets.load_asset(out+"/"+n.replace("AS_Ladder1","MM_OrionLadder"))
    length=src.get_play_length()
    frames=round(length*30)
    times=[length*i/frames for i in range(frames+1)]
    root_keys=[u.AnimationLibrary.get_bone_pose_for_time(src,"root",t,False).translation for t in times]
    for axis,curve in [("z","OrionLadderRise"),("y","OrionLadderReach")]:
        vals=[getattr(v,axis) for v in root_keys]
        delta=vals[-1]-vals[0]
        if abs(delta)<1:continue
        norm=[(v-vals[0])/delta for v in vals]
        u.AnimationLibrary.add_curve(dest,curve,u.RawCurveTrackTypes.RCT_FLOAT,False)
        u.AnimationLibrary.add_float_curve_keys(dest,curve,times,norm)
        u.log(f"LADDER_DATA {n} {curve} {list(round(x,2) for x in norm[::max(1,frames//8)])}")
    assert assets.save_loaded_asset(dest,False)
