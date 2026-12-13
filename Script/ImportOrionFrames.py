"""Import the ArtSource maps without rebuilding room geometry or material graphs."""
import unreal as u,struct
from pathlib import Path
root=Path(u.Paths.project_dir())
src=root/'ArtSource/UI/DeckPlans'
walls=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
tools=u.AssetToolsHelpers.get_asset_tools()
tasks=[]
def add(folder,source,name):
    dest='/Game/ThirdPerson/OrionWayfinding/'+folder
    assert source.is_file(),source
    task=u.AssetImportTask()
    task.set_editor_properties(dict(filename=str(source.resolve()),destination_path=dest,destination_name=name,
        automated=True,replace_existing=True,replace_existing_settings=False,save=False,factory=u.TextureFactory()))
    tasks.append((task,dest+'/'+name,source))
for deck in globals().get('DECKS',range(6,15)):
    code=f'D{deck:02d}'
    group='FramePlans' if deck in (10,11) else 'DeckPacks'
    for side in ('Port','Starboard'):
        wall='Orion_'+code+'_'+side+'Wall'
        add('DeckPlans',walls/(wall+'.png'),wall)
        png=src/(code+'-'+side+'Wall.png')
        if png.exists():add(group,png,'T_'+code+'_'+side+'Wall')
    for n in range(1,11):
        add(group,src/f'{code}-F{n:02d}.png',f'T_{code}_F{n:02d}')
for start in range(0,len(tasks),8):
    batch=tasks[start:start+8]
    tools.import_asset_tasks([t for t,_,_ in batch])
    for t,path,source in batch:
        assert t.imported_object_paths and t.imported_object_paths[0].split('.')[0]==path,(path,t.imported_object_paths)
        texture=assets.load_asset(path)
        assert isinstance(texture,u.Texture2D)
        assert struct.unpack('>II',source.read_bytes()[16:24])==((3840,2160) if 'Wall' in path else (1920,1700)),path
        texture.set_editor_property('never_stream',False)
        assert assets.save_loaded_asset(texture,False),path
        u.log('OrionMapSaved '+path+' '+str((texture.blueprint_get_size_x(),texture.blueprint_get_size_y())))
u.log('OrionPlansComplete '+str(len(tasks)))
