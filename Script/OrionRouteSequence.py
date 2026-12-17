"""In the UE Python console run import_take("Bridge01") after Orion.Route.Stop.
The sequence uses launch-bay local coordinates. For moving hulls set the sequence
transform origin to the launch bay frame before playback. Never overwrite a take.
"""
import csv
import math
from pathlib import Path
import unreal as u


def import_take(name, folder='/Game/Orion/Routes'):
    if not name or len(name)>64 or not name.replace('_','a').replace('-','a').isalnum():
        raise ValueError('Use a route name without a path')
    source=Path(u.Paths.project_saved_dir())/'Routes'/(name+'.csv')
    with source.open(encoding='utf-8-sig', newline='') as stream:
        take=csv.DictReader(stream)
        frames={}
        last=-1
        for row in take:
            t=float(row['Seconds'])
            values=[float(row[k]) for k in ('CameraX','CameraY','CameraZ','Roll','Pitch','Yaw','FOV')]
            if t<=last or t<0 or not all(map(math.isfinite,values+[t])) or not 0<values[-1]<180:
                raise ValueError('Invalid take')
            last=t
            frames[round(t*30)]=values
    if len(frames)<2:
        raise ValueError('Take too short')
    assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
    label='LS_'+name.replace('-','_')
    if assets.does_asset_exist(folder+'/'+label):
        raise FileExistsError(label)
    seq=u.AssetToolsHelpers.get_asset_tools().create_asset(label,folder,u.LevelSequence,u.LevelSequenceFactoryNew())
    seq.set_display_rate(u.FrameRate(30,1))
    end=max(frames)+1
    seq.set_playback_start(0)
    seq.set_playback_end(end)
    cam=seq.add_spawnable_from_class(u.CameraActor)
    section=cam.add_track(u.MovieScene3DTransformTrack).add_section()
    section.set_range(0,end)
    channels=list(section.get_channels_by_type(u.MovieSceneScriptingDoubleChannel))
    for ch in channels[6:9]:
        ch.set_default(1.)
    lens=cam.add_track(u.MovieSceneFloatTrack)
    lens.set_property_name_and_path('FieldOfView','CameraComponent.FieldOfView')
    optical=lens.add_section()
    optical.set_range(0,end)
    keys=channels[:6]+list(optical.get_channels_by_type(u.MovieSceneScriptingFloatChannel))
    assert len(keys)==7
    previous=None
    for frame,values in frames.items():
        if previous:
            for j in range(3,6):
                values[j]=previous[j]+math.remainder(values[j]-previous[j],360)
        for channel,value in zip(keys,values):
            channel.add_key(u.FrameNumber(frame),value,interpolation=u.MovieSceneKeyInterpolation.LINEAR)
        previous=values
    cut=seq.add_track(u.MovieSceneCameraCutTrack).add_section()
    cut.set_range(0,end)
    cut.set_camera_binding_id(seq.get_binding_id(cam))
    assert all(len(ch.get_keys())==len(frames) for ch in keys)
    assert assets.save_loaded_asset(seq,False)
    u.log(f'Orion take {name} saved with {len(frames)} keyed frames')
    return seq
