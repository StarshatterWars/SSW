"""Create the Janek recovery camera relative to the centre of a 24 m fighter.
The game samples the 30 Hz shot against taxi distance and tug events.
"""
import math
import unreal as u
folder='/Game/Assets/Ground/JanekAirbase'
label='LS_JanekRecovery'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
assert not assets.does_asset_exist(folder+'/'+label)
seq=u.AssetToolsHelpers.get_asset_tools().create_asset(label,folder,u.LevelSequence,u.LevelSequenceFactoryNew())
seq.set_display_rate(u.FrameRate(30,1))
seq.set_playback_start(0)
seq.set_playback_end(631)
cam=seq.add_spawnable_from_class(u.CameraActor)
section=cam.add_track(u.MovieScene3DTransformTrack).add_section()
section.set_range(0,631)
channels=list(section.get_channels_by_type(u.MovieSceneScriptingDoubleChannel))
for ch in channels[6:9]: ch.set_default(1.)
# Dolly down behind the wing, cut to the tractor, then drift back through the open door.
for frame,x,y,z in [(0,-34,-12,13),(135,-30,-16,10),(299,-25,-17,8),
                    (300,29,-15,5),(390,28,-12,4),(420,28,-12,4),
                    (495,29,-7,3),(570,30,-4,2.3),(630,32,-3,2.2)]:
    pitch=math.degrees(math.atan2(-z,math.hypot(x,y)))
    yaw=math.degrees(math.atan2(-y,-x))
    for ch,value in zip(channels,[x*100,y*100,z*100,0,pitch,yaw]):
        ch.add_key(u.FrameNumber(frame),value,interpolation=u.MovieSceneKeyInterpolation.LINEAR)
cut=seq.add_track(u.MovieSceneCameraCutTrack).add_section()
cut.set_range(0,631)
cut.set_camera_binding_id(seq.get_binding_id(cam))
assert all(len(c.get_keys())==9 for c in channels[:6])
assert assets.save_loaded_asset(seq,False)
u.log('JanekRecovery camera saved')
