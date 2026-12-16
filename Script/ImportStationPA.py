"""Run in Unreal Editor after BuildStationAmbience.py and MixStationPA.py."""
from pathlib import Path
import unreal as u
import wave

root = Path(u.Paths.project_dir())
pa = root/'ArtSource/Audio/StationPA'
editor = u.get_editor_subsystem(u.EditorAssetSubsystem)
tools = u.AssetToolsHelpers.get_asset_tools()
verify = '-VerifyStationPA' in u.SystemLibrary.get_command_line()

for name in ('Orion','Manticore','GroundBase'):
    folder = '/Game/Audio/Announcements/'+name
    files = sorted((pa/name).glob('*.wav')) + [root/'Saved/StationPA'/(name+'Bed.wav')]
    assert len(files)==(10 if name=='GroundBase' else 81)
    for path in files:
        bed = path.stem == name+'Bed'
        asset = folder+'/'+path.stem
        if not verify:
            task = u.AssetImportTask()
            task.set_editor_properties(dict(filename=str(path.resolve()), destination_path=folder,
                automated=True, replace_existing=True, save=False))
            tools.import_asset_tasks([task])
            assert task.get_editor_property('imported_object_paths'),path
        sound = editor.load_asset(asset)
        assert isinstance(sound,u.SoundWave),asset
        with wave.open(str(path),'rb') as w:
            assert abs(sound.get_editor_property('duration')-w.getnframes()/w.getframerate())<.05,asset
        if not verify:
            sound.set_editor_property('looping',bed)
            if bed:
                sound.set_editor_property('loading_behavior',u.SoundWaveLoadingBehavior.LOAD_ON_DEMAND)
            assert editor.save_loaded_asset(sound,False)
        assert sound.get_editor_property('looping')==bed
    u.log('STATION_PA_OK '+name+' '+str(len(files)))
