"""Fit room Blueprints and frame pictures to the baked Deck 10 replacement."""
from pathlib import Path
import json
import sys
import unreal

root=Path(unreal.Paths.project_dir())
sys.path.insert(0,str(root/'Script'))
from ExportOrionLaunchLayout import export_layout
from FurnishOrionDeck11Branches import fitted_prop, LIVING, DESK, CHAIR, LOCKER

data=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionD10ApprovedLayout.json').read_text())
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
tools=unreal.AssetToolsHelpers.get_asset_tools()
edit=unreal.MaterialEditingLibrary
floor=185.8252861
quarters='/Game/Models/Orion/Quarters'
plans='/Game/ThirdPerson/OrionWayfinding/FramePlans'
room_folder='Orion Deck 10 room furnishings'
map_folder='Orion Deck 10 frame pictures'
reuse={
    'Medbay':'Medbay','Officers mess':'MessSection','Crew lounge':'CrewDayrooms','Quiet rooms':'QuietRooms',
    'Duty offices':'DutyOffices','Crew services':'CrewSupportCompact','Stores':'ServiceStores',
    'Communal heads':'CommunalHead','Workshops':'Maintenance','Crew berths':'CrewBerths',
}

def make_room_class(name,props):
    path=f'{quarters}/{name}'
    if assets.does_asset_exist(path):
        return unreal.load_class(None,f'{path}.{name}_C')
    factory=unreal.BlueprintFactory()
    factory.set_editor_property('parent_class',unreal.OrionOfficerQuarters)
    bp=tools.create_asset(name,quarters,unreal.Blueprint,factory)
    assert bp,name
    unreal.BlueprintEditorLibrary.compile_blueprint(bp)
    cls=bp.generated_class()
    defaults=unreal.get_default_object(cls)
    defaults.modify()
    defaults.set_editor_property('has_monitor',False)
    defaults.set_editor_property('furnishings',props)
    assert assets.save_loaded_asset(bp,False)
    return cls

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene=actors.get_all_level_actors()
assert sum(a.get_actor_label()=='Deck 10 room identifier' and str(a.get_folder_path())=='Orion Deck 10 replacement'
           for a in scene)==52

classes={}
for kind,suffix in reuse.items():
    name='BP_OrionDeck11'+suffix
    classes[kind]=unreal.load_class(None,f'{quarters}/{name}.{name}_C')
classes['Officers quarters']=make_room_class('BP_OrionDeck10OfficerCabin',[
    fitted_prop(LIVING+'BedroomMeshes/SM_BedFrameV001',-264,267,0,125,222,45,0),
    fitted_prop(LIVING+'BedroomMeshes/SM_Mattress',-264,267,42,114,204,18,0),
    fitted_prop(LOCKER,-275,765,0,120,70,205,180),
    fitted_prop(DESK,260,745,0,140,70,80,0),
    fitted_prop(CHAIR,260,654,0,52,53,95,180),
])
classes['Officers club']=make_room_class('BP_OrionDeck10OfficersClub',[
    fitted_prop(LIVING+'StackKitchMeshes/SM_BarTopStraight',-250,270,88,235,75,16,0),
    fitted_prop(LIVING+'FurnitureMeshes/SM_CoffeeTable_A',255,740,0,115,58,53,0),
    fitted_prop(LIVING+'FurnitureMeshes/SM_Sofa_LoveSeat_V008',255,845,0,150,83,93,180),
    *[fitted_prop(LIVING+'FurnitureMeshes/SM_BarStole',x,359,0,48,48,82,0) for x in (-322,-250,-178)],
])
assert all(classes.values())

placements=[]
for room in data['rooms']:
    x0,y0,x1,y1=(v*100 for v in room['bounds'])
    x,y=(x0+x1)/2,(y0+y1)/2
    side=room['side']
    pos=unreal.Vector(x,y-side*500,floor)
    yaw=0 if side>0 else 180
    t=unreal.Transform(location=pos,rotation=unreal.Rotator(yaw=yaw))
    cls=classes[room['name']]
    props=unreal.get_default_object(cls).get_editor_property('furnishings')
    assert props,room['name']
    for prop in props:
        mesh,tr=prop.get_editor_property('mesh'),prop.get_editor_property('transform')
        bounds=mesh.get_bounds()
        c,e=bounds.origin,bounds.box_extent
        points=[t.transform_location(tr.transform_location(c+unreal.Vector(i*e.x,j*e.y,0)))
                for i in (-1,1) for j in (-1,1)]
        assert all(x0+20<p.x<x1-20 and y0+20<p.y<y1-20 for p in points),(room['code'],mesh.get_name())
        assert max(p.x for p in points)<x-105 or min(p.x for p in points)>x+105,(room['code'],'aisle',mesh.get_name())
    placements.append((room,cls,pos,yaw))

plane=unreal.load_asset('/Engine/BasicShapes/Plane')
materials={}
for frame in range(1,11):
    name=f'D10_F{frame:02d}'
    task=unreal.AssetImportTask()
    for key,value in dict(filename=str(root/f'ArtSource/UI/D10-F{frame:02d}.png'),destination_path=plans,
                          destination_name=f'T_{name}',automated=True,replace_existing=True,
                          save=False,factory=unreal.TextureFactory()).items():
        task.set_editor_property(key,value)
    tools.import_asset_tasks([task])
    texture_path,=task.imported_object_paths
    texture=assets.load_asset(texture_path)
    assert (texture.blueprint_get_size_x(),texture.blueprint_get_size_y())==(1920,1700)
    assert assets.save_loaded_asset(texture,False)
    path=f'{plans}/M_{name}'
    material=assets.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(
        f'M_{name}',plans,unreal.Material,unreal.MaterialFactoryNew())
    edit.delete_all_material_expressions(material)
    material.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property('used_with_instanced_static_meshes',True)
    sample=edit.create_material_expression(material,unreal.MaterialExpressionTextureSample,-220,0)
    sample.set_editor_property('texture',texture)
    assert edit.connect_material_property(sample,'RGB',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material,False)
    materials[frame]=material

for a in scene:
    if str(a.get_folder_path()) in (room_folder,map_folder):
        assert actors.destroy_actor(a)
for room,cls,pos,yaw in placements:
    a=actors.spawn_actor_from_class(cls,pos,unreal.Rotator(yaw=yaw))
    assert a
    a.set_actor_label(room['code']+' '+room['name']+' / furnishings')
    a.set_folder_path(unreal.Name(room_folder))
for sign in data['signs']:
    frame,side=sign['frame'],sign['side']
    rotation=unreal.MathLibrary.make_rotation_from_axes(
        unreal.Vector(-side,0,0),unreal.Vector(0,0,-1),unreal.Vector(0,-side,0))
    a=actors.spawn_actor_from_class(unreal.StaticMeshActor,
        unreal.Vector(sign['x']*100,side*290,floor+176),rotation)
    a.set_actor_label(f'D10-F{frame:02d} frame plan / {"port" if side<0 else "starboard"}')
    a.set_folder_path(unreal.Name(map_folder))
    a.set_actor_scale3d(unreal.Vector(1.14,1.14*1700/1920,1))
    c=a.static_mesh_component
    c.set_static_mesh(plane)
    c.set_material(0,materials[frame])
    c.set_collision_profile_name('NoCollision')
    c.set_cast_shadow(False)
    a.set_actor_enable_collision(False)

assert levels.save_current_level()
export_layout(start)
live=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
live_rooms=live.get_editor_property('officer_quarters')
for room,cls,pos,_ in placements:
    assert any(p.get_editor_property('room_class')==cls
               and not p.get_editor_property('unfurnished')
               and (p.get_editor_property('transform').translation-pos).length()<1
               for p in live_rooms),room['code']
for material in materials.values():
    groups=[g for g in live.get_editor_property('mesh_groups') if material in g.get_editor_property('materials')]
    assert sum(len(g.get_editor_property('transforms')) for g in groups)==2
    assert all(not g.get_editor_property('walk_collision') for g in groups)
unreal.log(f'ORION_D10_FURNISHINGS_SAVED rooms={len(placements)} maps={len(data["signs"])}')
unreal.SystemLibrary.quit_editor()
