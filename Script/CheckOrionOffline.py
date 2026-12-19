"""Run via UnrealEditor-Cmd -ExecutePythonScript in an isolated editor process, never in an open working level."""
from pathlib import Path
import hashlib, unreal as u, runpy, traceback
root=Path(u.Paths.project_dir()).resolve()

def textures():
    assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
    sources=set()
    for i in range(1,15):
        for side in ('Port','Starboard'):
            name=f'Orion_D{i:02d}_{side}Wall'
            path='ThirdPerson/OrionWayfinding/DeckPlans/'+name
            f=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'/(name+'.png')
            t=assets.load_asset('/Game/'+path)
            assert isinstance(t,u.Texture2D),name
            assert (t.blueprint_get_size_x(),t.blueprint_get_size_y())==(3840,2160),name
            assert not t.get_editor_property('never_stream') and t.get_editor_property('lod_group')==u.TextureGroup.TEXTUREGROUP_WORLD,name
            assert Path(t.get_editor_property('asset_import_data').get_first_filename()).resolve()==f,name
            digest=hashlib.md5(f.read_bytes()).hexdigest()
            assert digest.encode() in (root/'Content'/(path+'.uasset')).read_bytes().lower(),name
            sources.add(digest)
    assert len(sources)==28,len(sources)
failed=[]
for task in ['textures','CheckOrionCommandClearance','CheckOrionMaterials','CheckOrionLowerDecks']:
    try:
        if task=='textures':textures()
        else:runpy.run_path(str(root/'Script'/(task+'.py')))
        u.log('OFFLINE7 PASS '+task)
    except Exception:
        u.log_error('OFFLINE7 FAIL '+task+' '+traceback.format_exc())
        failed.append(task)
assert not failed,failed
