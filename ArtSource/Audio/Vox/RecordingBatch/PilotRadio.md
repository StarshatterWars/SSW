# Supplemental pilot radio

Flight radio > Pilot calls opens the five groups on the naval call sheet. These are manual local pilot calls and do not issue wingman orders. Radio silence disables them. Control / Landing > Request ATIS offers the matching pilot reply as item 1 on the received report.

## Import a partial batch

1. Review the cut. Copy only approved, individually named WAVs to ArtSource/Audio/Vox/Approved/<bank>/ using NavalAviation.csv, PilotATIS.csv, PoliceCustoms.csv and ShipNamesExtra.csv in RecordingBatch. Keep the dry masters and work copies outside Approved. Use mono 44.1 kHz 16-bit PCM. Do not put whole session recordings here.
2. From the project root run python -B Script/ImportPilotRadio.py. It validates all 2,032 mappings, filenames and approved audio. Saved/Logs/MissingPilotCalls.txt lists unapproved files. The existing numbered banks are untouched.
3. In this project's Unreal Editor Python console run the following. This imports missing SoundWaves and skips existing assets. For a replacement take, reimport the existing SoundWave in the editor.

    import os, runpy, unreal
    os.environ["SSW_IMPORT_RADIO"] = "1"
    try:
        runpy.run_path(os.path.join(unreal.Paths.project_dir(), "Script/ImportPilotRadio.py"), run_name="__main__")
    finally:
        os.environ.pop("SSW_IMPORT_RADIO", None)

4. Optional Sound Cue variations go alongside the wave with suffix _Cue, for example /Game/Audio/Vox/Pilots/1/nav_bingo_Cue. Use alternate takes of the same voice inside a cue. The game picks the bank first, then the cue, then the plain wave. Without either it shows the caption. /Game/Audio is included during cooking. Recook for packaged builds. No C++ table rebuild is required for these 66 calls per voice.

The eight Police Zodiac lines are automatic in the local Traffic Stop mission. The mission supplies the confirmed scan outcome. The player voice is selected before looking up a cue or wave.

The 61 optional ship names are separate from the 66 pilot calls. After importing named ships run python Script/BuildVoiceBatch.py --index-imports and rebuild the client for legacy ship-name composition. That tool also regenerates the main recording sheets, so check for edits first. The add-on never creates ships or changes the OOB.
