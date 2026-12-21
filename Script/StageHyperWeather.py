"""Stage Proxima III Hyper weather through importer without overwriting game assets."""
from pathlib import Path
import filecmp
import json
import re
import shutil

root = Path(__file__).resolve().parents[1]
donor = Path('D:/ProximaIII/Content')
importer = Path('D:/GameDev/Unreal/importer/Content')
if not (importer.parent / 'importer.uproject').is_file():
    raise RuntimeError('Missing UE importer project')
queue = ['Hyper/DayNightCycle/SimpleClouds/MI_SimpleVolumetricClouds',
         'Hyper/ResourcePack/Environments/Weather/Materials/MI_RainDrop',
         'Hyper/ResourcePack/Environments/Weather/Materials/MI_FreezeScreen',
         'Hyper/ResourcePack/Sounds/Weather/Heavy_Rain',
         'Hyper/ResourcePack/Sounds/Weather/Light_Rain']
seen = set()
files = []
while queue:
    name = queue.pop()
    if name in seen:
        continue
    seen.add(name)
    if not re.fullmatch(r'[\w/-]+', name) or name.startswith('/'):
        raise ValueError(name)
    src = donor / (name + '.uasset')
    if not src.is_file():
        raise FileNotFoundError(src)
    with src.open('rb') as fp:
        queue.extend(v.decode() for v in re.findall(rb'/Game/([\w/-]+)', fp.read(524288)))
    for ext in ['.uasset', '.ubulk', '.uexp']:
        rel = name + ext
        if (donor / rel).is_file():
            files.append(rel)

def stage(source, destination, verify_existing):
    added = []
    for rel in files:
        src, out = source / rel, destination / rel
        if out.exists():
            if verify_existing and not filecmp.cmp(src, out, shallow=False):
                raise ValueError('Different importer package: ' + rel)
            continue
        out.parent.mkdir(exist_ok=True, parents=True)
        with src.open('rb') as stream, out.open('xb') as dest:
            shutil.copyfileobj(stream, dest)
        added.append(rel)
    return added

stage(donor, importer, True)
added = stage(importer, root / 'Content', False)
if added:
    (root / 'Saved/HyperWeatherAdded.json').write_text(json.dumps(added, indent=2))
print('Verified importer files', len(files), 'New SSW files', len(added))
