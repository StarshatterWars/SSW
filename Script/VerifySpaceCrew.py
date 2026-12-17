"""Validate the imported crew sequences against their supplied Manny skeleton."""
from pathlib import Path
from collections import Counter
import unreal as u

pack = 'Space_Crew_Animation'
base = Path(u.Paths.project_content_dir()) / pack / 'Animations'
assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
rig = assets.load_asset(f'/Game/{pack}/Demo/Characters/Mannequins/Meshes/SK_Mannequin')
assert rig
counts = Counter()
for source in sorted(base.rglob('*.uasset')):
    name = source.relative_to(base).with_suffix('').as_posix()
    clip = assets.load_asset(f'/Game/{pack}/Animations/{name}')
    assert isinstance(clip, u.AnimSequence), name
    assert clip.get_editor_property('skeleton') == rig, name
    assert clip.get_play_length() > 0, name
    counts[name.split('/')[0]] += 1
u.log('Orion space crew clips verified ' + str(counts))
assert counts == dict(Cargo=4, Computer=11, General_Worker=12, Maintenance=11,
                      **{'Zero-Gravity':18}), counts
