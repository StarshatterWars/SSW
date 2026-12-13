"""Bake the four squadron crests onto the Frame 6 inboard bulkheads."""
from pathlib import Path
import json,unreal as u
root=Path(u.Paths.project_dir()).resolve()
d=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionRoomIndex.json').read_text(encoding='utf8'))['decks']['11']
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
tools=u.AssetToolsHelpers.get_asset_tools()
edit=u.MaterialEditingLibrary
folder='/Game/Models/Orion/Squadrons'
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
decals=[item for item in layout.get_editor_property('decals') if not item.get_editor_property('material') or not item.get_editor_property('material').get_path_name().startswith(folder+'/M_Orion')]
added=set()
for room in d['rooms']:
    if not room['name'].endswith(' Squadron Bar'):continue
    name=room['name'].split()[0]
    src=root/'ArtSource/UI/Orion'/('T_Orion'+name+'.png')
    if not assets.does_asset_exist(folder+'/'+src.stem) or globals().get('REIMPORT'):
        task=u.AssetImportTask()
        task.set_editor_properties(dict(filename=str(src),automated=True,destination_path=folder,replace_existing=True,save=True))
        tools.import_asset_tasks([task])
    texture=assets.load_asset(folder+'/'+src.stem)
    assert isinstance(texture,u.Texture2D)
    matname='M_Orion'+name
    path=folder+'/'+matname
    if assets.does_asset_exist(path):
        mat=assets.load_asset(path)
    else:
        mat=tools.create_asset(matname,folder,u.Material,u.MaterialFactoryNew())
        mat.set_editor_property('blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property('material_domain',u.MaterialDomain.MD_DEFERRED_DECAL)
        sample=edit.create_material_expression(mat,u.MaterialExpressionTextureSample,-350,0)
        sample.set_editor_property('texture',texture)
        assert edit.connect_material_property(sample,'RGB',u.MaterialProperty.MP_BASE_COLOR)
        assert edit.connect_material_property(sample,'A',u.MaterialProperty.MP_OPACITY)
        edit.recompile_material(mat)
        assert assets.save_loaded_asset(mat,False)
    assert mat.get_editor_property('blend_mode')==u.BlendMode.BLEND_TRANSLUCENT
    assert mat.get_editor_property('material_domain')==u.MaterialDomain.MD_DEFERRED_DECAL
    side=room['side']
    cx=(room['bounds'][0]+room['bounds'][2])*50
    item=u.OrionLaunchDecal()
    v=u.Vector(cx+231*side,side*906,d['floor_z_cm']+165)
    item.set_editor_property('transform',u.Transform(location=v,rotation=u.Rotator(yaw=-90*side,roll=90)))
    item.set_editor_property('size',u.Vector(12,63,63))
    item.set_editor_property('material',mat)
    decals.append(item)
    added.add(name)
assert len(added)==4
layout.set_editor_property('decals',decals)
assert assets.save_loaded_asset(layout,False)
u.log('OrionCrests '+str(sorted(added)))
