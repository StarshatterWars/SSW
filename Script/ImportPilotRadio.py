"""Dry run with Python. Run in the Unreal Python console with SSW_IMPORT_RADIO=1 to import approved clips."""
import csv
import os
from pathlib import Path
import re
import wave
import struct

ROOT = Path(__file__).resolve().parents[1]
VOX = ROOT / 'ArtSource/Audio/Vox'
APPROVED = VOX / 'Approved'
SETS = {'NavalAviation': 32, 'PilotATIS': 26, 'PoliceCustoms': 8}


def catalog():
    header = (ROOT / 'Source/StarshatterWars/Game/PilotRadioCalls.h').read_text()
    calls = re.findall(r'\{ "((?:nav_|atis_|customs_)\w+)", "([^"]+)" \}', header)
    groups = re.findall(r'\{"[^"]+",(\d+),(\d+)\}', header)
    if [n for a,b in groups for n in range(int(a),int(a)+int(b))] != list(range(32)):
        raise ValueError('Incorrect pilot menu coverage')
    if len(calls) != 66 or len(set(k for k,_ in calls)) != 66:
        raise ValueError('Incorrect pilot radio catalog')
    sets = dict(SETS)
    audit = VOX/'RecordingBatch/ShipNamesExtraAudit.csv'
    if audit.exists():
        with audit.open(encoding='utf-8-sig', newline='') as f:
            names = [r['Name'] for r in csv.DictReader(f) if r['Decision']=='Add']
        sets['ShipNamesExtra'] = len(names)
        for name in names:
            if not re.fullmatch(r'[a-zA-Z]+(?: [a-zA-Z]+)*', name):
                raise ValueError(name)
            calls.append((name.lower().replace(' ','_'), name+'.'))
    entries = {}
    offset = 0
    for name,count in sets.items():
        with (VOX / 'RecordingBatch' / (name+'.csv')).open(encoding='utf-8-sig', newline='') as f:
            rows = list(csv.DictReader(f))
        if len(rows) != count*16:
            raise ValueError(name)
        for n,row in enumerate(rows):
            bank, line = divmod(n,count)
            bank = str(bank+1)
            key,caption = calls[offset+line]
            package = f'/Game/Audio/Vox/Pilots/{bank}/{key}'
            if (row['Bank'],row['Line'],row['Say'],row['WAV'],row['UE asset']) != (
                    bank,str(line+1),caption,key+'.wav',package+'.'+key):
                raise ValueError(f'Mismatch in {name} row {n+2}')
            if APPROVED/bank/row['WAV'] in entries:
                raise ValueError(f'Duplicate destination {key}')
            entries[APPROVED/bank/(key+'.wav')] = package
        offset += count
    return entries


def validate(path):
    with wave.open(str(path),'rb') as f:
        if f.getparams()[:3] != (1,2,44100) or not 4410 <= f.getnframes() <= 441000:
            raise ValueError(f'Expected 0.1 to 10 s mono 44.1 kHz 16-bit WAV: {path}')
        data = f.readframes(f.getnframes())
        if len(data) != 2*f.getnframes():
            raise ValueError(f'Truncated: {path}')
        peak = max(abs(v) for v, in struct.iter_unpack('<h',data))
        if not 160 < peak < 32767:
            raise ValueError(f'Silent or clipped: {path}')


def run():
    entries = catalog()
    extras = set(APPROVED.glob('*/*.wav'))-set(entries)
    if extras:
        raise ValueError(f'Unexpected approved file: {next(iter(extras))}')
    ready = {}
    missing = []
    for path,package in entries.items():
        if path.is_file():
            validate(path)
            ready[path] = package
        else:
            missing.append(str(path.relative_to(APPROVED)))
    report = ROOT/'Saved/Logs/MissingPilotCalls.txt'
    report.parent.mkdir(parents=True,exist_ok=True)
    report.write_text('\n'.join(missing),encoding='utf-8')
    print(f'{len(entries)} checked, {len(ready)} approved, {len(missing)} missing. {report}')
    if not ready or os.getenv('SSW_IMPORT_RADIO') != '1':
        return
    import unreal
    if Path(unreal.Paths.project_dir()).resolve() != ROOT:
        raise RuntimeError('Wrong Unreal project')
    library = unreal.EditorAssetLibrary
    tasks = []
    for path,package in ready.items():
        if library.does_asset_exist(package):
            if not isinstance(library.load_asset(package),unreal.SoundWave):
                raise RuntimeError(f'Unexpected existing asset {package}')
            continue
        task = unreal.AssetImportTask()
        for k,v in dict(filename=str(path),destination_path=package.rsplit('/',1)[0],
                        destination_name=path.stem,automated=True,replace_existing=False,
                        save=True).items():
            task.set_editor_property(k,v)
        tasks.append(task)
    if tasks:
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    for package in ready.values():
        if not isinstance(library.load_asset(package),unreal.SoundWave):
            raise RuntimeError(f'Import failed for {package}')
    print(f'{len(tasks)} imported, {len(ready)-len(tasks)} preserved')


if __name__ == '__main__':
    run()
