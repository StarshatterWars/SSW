"""Install Orion's Decks 5–9 and 12–14 room and corridor packs."""
from collections import defaultdict
from pathlib import Path
import json
import math
import sys

import unreal

root=Path(unreal.Paths.project_dir())
sys.path.insert(0,str(root/'Script'))
from ExportOrionLaunchLayout import export_layout

data=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionDeckPackPlacement.json').read_text())
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
asset_tools=unreal.AssetToolsHelpers.get_asset_tools()
edit=unreal.MaterialEditingLibrary
base='Orion installed deck packs'
destination='/Game/ThirdPerson/OrionWayfinding/DeckPacks'
quarter_dir='/Game/Models/Orion/Quarters'
cube=assets.load_asset('/Engine/BasicShapes/Cube')
plane=assets.load_asset('/Engine/BasicShapes/Plane')
BULKHEAD_CM=18.0
wall=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
trim=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
lens=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideNormal')
leaf=assets.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_')
assert all((cube,plane,wall,trim,lens,leaf))
colors={5:'Green',6:'Green',7:'Yellow',8:'Yellow',9:'Orange',12:'Red',13:'Brown',14:'Brown'}
blueprints={
    'Briefing':'Briefing','Training':'Training','Planning':'Planning','Crew services':'CrewSupportCompact',
    'Duty offices':'DutyOffices','Crew berths':'CrewBerths','Communal heads':'CommunalHead',
    'Medical triage':'MedicalTriage','Service stores':'ServiceStores','Research lab':'MedicalTriage',
    'Medbay':'Medbay','Supply stores':'ServiceStores','Maintenance':'Maintenance',
    'Crew lounge':'CrewDayrooms','Quiet rooms':'QuietRooms','Recreation lockers':'LockerRoom',
    'Crew mess':'MessSection','Power distribution':'Maintenance','Environmental plant':'Maintenance',
    'Uniform issue':'LockerRoom','Laundry':'ServiceStores','Launch support shop':'Maintenance',
    'Equipment store':'ServiceStores','Engineering crew services':'CrewSupportCompact',
    'Engineering workshop':'Maintenance','Damage control stores':'ServiceStores',
    'Cargo receiving':'ServiceStores','Freight office':'DutyOffices','Refrigerated stores':'MedicalStores',
    'Aviation equipment store':'ServiceStores','Aircrew equipment workshop':'Maintenance',
    'Environmental service stores':'ServiceStores','Deck crew support':'CrewSupportCompact',
    'Engineering spares':'ServiceStores','Cargo inspection':'ServiceStores',
}
classes={suffix:unreal.load_class(None,f'{quarter_dir}/BP_OrionDeck11{suffix}.BP_OrionDeck11{suffix}_C')
         for suffix in set(blueprints.values())}
assert all(classes.values())

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene=actors.get_all_level_actors()
assert all(any(a.get_actor_label()==f'Deck {deck} welded slab' for a in scene) for deck in data)

def spawn(cls,name,group,location,rotation=None):
    a=actors.spawn_actor_from_class(cls,unreal.Vector(*location),rotation or unreal.Rotator())
    assert a,name
    a.set_actor_label(name)
    a.set_folder_path(unreal.Name(group))
    return a

def transform(location,dimensions,yaw=0):
    return unreal.Transform(location=unreal.Vector(*location),rotation=unreal.Rotator(yaw=yaw),
                            scale=unreal.Vector(*(d/100 for d in dimensions)))

def batch(group,name,material,transforms,collide=False):
    if not transforms:
        return
    a=spawn(unreal.OrionLaunchFloorPanels,name,group,(0,0,0))
    tag='OrionDeckPackWalls' if collide else 'OrionDeckBand'
    a.set_editor_property('tags',[unreal.Name(tag)])
    c=a.get_editor_property('panels')
    c.set_static_mesh(cube)
    c.set_material(0,material)
    c.set_collision_profile_name('BlockAll' if collide else 'NoCollision')
    c.set_cast_shadow(False)
    c.add_instances(transforms,False)

def plaque(group,name,value,position,yaw,size):
    a=spawn(unreal.TextRenderActor,name,group,position,unreal.Rotator(yaw=yaw))
    c=a.text_render
    c.set_text(value)
    c.set_world_size(size)
    c.set_text_render_color(unreal.Color(231,239,249,255))
    c.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    c.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)

def light(group,floor,x,y,intensity,radius):
    a=spawn(unreal.PointLight,'Deck pack ceiling light',group,(x,y,floor+303))
    c=a.get_component_by_class(unreal.PointLightComponent)
    c.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
    c.set_intensity(intensity)
    c.set_attenuation_radius(radius)
    c.set_cast_shadows(False)

def ensure_picture(source):
    name=source.stem.replace('-','_')
    material_path=f'{destination}/M_{name}'
    if assets.does_asset_exist(material_path):
        return assets.load_asset(material_path)
    task=unreal.AssetImportTask()
    for field,value in dict(filename=str(source),destination_path=destination,destination_name=f'T_{name}',
                            automated=True,replace_existing=True,save=False,factory=unreal.TextureFactory()).items():
        task.set_editor_property(field,value)
    asset_tools.import_asset_tasks([task])
    path,=task.imported_object_paths
    texture=assets.load_asset(path)
    assert isinstance(texture,unreal.Texture2D),source
    assert assets.save_loaded_asset(texture,False)
    material=asset_tools.create_asset(f'M_{name}',destination,unreal.Material,unreal.MaterialFactoryNew())
    material.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property('used_with_instanced_static_meshes',True)
    sample=edit.create_material_expression(material,unreal.MaterialExpressionTextureSample,-220,0)
    sample.set_editor_property('texture',texture)
    assert edit.connect_material_property(sample,'RGB',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material,False)
    return material

def picture(group,name,material,x,y,z,side,width,aspect):
    rotation=unreal.MathLibrary.make_rotation_from_axes(
        unreal.Vector(-side,0,0),unreal.Vector(0,0,-1),unreal.Vector(0,-side,0))
    a=spawn(unreal.StaticMeshActor,name,group,(x,y,z),rotation)
    a.set_actor_scale3d(unreal.Vector(width/100,width/aspect/100,1))
    c=a.static_mesh_component
    c.set_static_mesh(plane)
    c.set_material(0,material)
    c.set_collision_profile_name('NoCollision')
    c.set_cast_shadow(False)
    a.set_actor_enable_collision(False)

def furnish(group,room,floor):
    x0,y0,x1,y1=(v*100 for v in room['bounds'])
    x,y=(x0+x1)/2,(y0+y1)/2
    side=room['side']
    cls=classes[blueprints[room['name']]]
    yaw=0 if side>0 else 180
    # The Deck 11 furnishing templates use a local 0–1000 cm depth.
    pos=(x,y-side*500,floor)
    world=unreal.Transform(location=unreal.Vector(*pos),rotation=unreal.Rotator(yaw=yaw))
    props=unreal.get_default_object(cls).get_editor_property('furnishings')
    for prop in props:
        prop_shape=prop.get_editor_property('mesh').get_bounds()
        local=prop.get_editor_property('transform')
        c,e=prop_shape.origin,prop_shape.box_extent
        corners=[world.transform_location(local.transform_location(c+unreal.Vector(i*e.x,j*e.y,0)))
                 for i in (-1,1) for j in (-1,1)]
        assert all(x0+16<p.x<x1-16 and y0+16<p.y<y1-16 for p in corners),room['code']
        assert max(p.x for p in corners)<x-105 or min(p.x for p in corners)>x+105,room['code']
    a=spawn(cls,room['code']+' furnishings',group,pos,unreal.Rotator(yaw=yaw))
    return cls,a.get_actor_location()

def room_door(group,room,floor):
    x,y=(v*100 for v in room['door'])
    side=room['side']
    a=spawn(unreal.PersonnelSlidingDoor,room['code']+' sliding door',group,
            (x,y,floor+105),unreal.Rotator(yaw=0 if side>0 else 180))
    component=a.get_editor_property('leaf_mesh')
    extent,pivot=leaf.get_bounds().box_extent,leaf.get_bounds().origin
    scale=unreal.Vector(87/max(extent.x,1),10/max(extent.y,1),105/max(extent.z,1))
    component.set_static_mesh(leaf)
    component.set_relative_scale3d(scale)
    component.set_relative_location(unreal.Vector(-pivot.x*scale.x,-pivot.y*scale.y,-pivot.z*scale.z),False,True)
    return x,y

def overlap_room(room,c,e):
    x0,y0,x1,y1=(n*100 for n in room['bounds'])
    return c.x+e.x>x0 and c.x-e.x<x1 and c.y+e.y>y0 and c.y-e.y<y1

def old_content(a,deck,row):
    name=a.get_actor_label()
    group=str(a.get_folder_path())
    floor=row['floor']
    c,e=a.get_actor_bounds(False)
    stamp=f'D{deck:02d}-'
    if group.startswith(base):
        return True
    if not floor-38 <= c.z-e.z <= floor+365 or c.z>floor+395:
        return False
    lower=name.lower()
    if group==f'Orion forward deck reservations/Deck {deck:02d}':
        return deck<=9 or any(overlap_room(r,c,e) for r in row['rooms'])
    if deck>=12:
        return False
    if group==f'Orion full transverse passages/Deck {deck:02d}':
        return True
    if group.startswith('Orion frame corridor'):
        return name.startswith(stamp) or name.startswith('Aft frame link')
    if any(word in lower for word in ('stair','lift','window','shaft','landing','freight','welded','hull','observation')):
        return False
    if abs(c.y)>9500 or c.x>61000 or (11000<c.x<12940 and abs(c.y)<4050):
        return False
    if group==f'Orion enlisted berthing/Deck {deck:02d}/Port' or group==f'Orion enlisted berthing/Deck {deck:02d}/Starboard':
        return any(overlap_room(r,c,e) for r in row['rooms'])
    if group in ('Orion accommodation infill','Orion central core','Orion Deck 5 and 6','Orion Deck 7 access',
                 'Orion interior consistency','Orion corridor center lighting','Orion corridor floor lighting'):
        return any(overlap_room(r,c,e) for r in row['rooms'])
    return False

to_remove={a for a in scene if any(old_content(a,int(deck),row) for deck,row in data.items())}
for a in to_remove:
    assert actors.destroy_actor(a)

def open_spine(group,deck,row,colliders,decor):
    if deck>9:
        return
    floor=row['floor']
    for a in scene:
        if a in to_remove or not isinstance(a,unreal.StaticMeshActor):
            continue
        group_name=str(a.get_folder_path())
        name=a.get_actor_label()
        c,e=a.get_actor_bounds(False)
        if abs(c.z-e.z-floor)>4 and not floor+90<c.z-e.z<floor+150:
            continue
        is_bridge=group_name=='Orion bridge lift transverse corridors' and (
            'inboard wall' in name or 'outboard port wall' in name)
        is_forward=group_name=='Orion enlisted berthing/Forward cross passage' and name=='Cross-ship passage wall'
        if not (is_bridge or is_forward):
            continue
        for y0,y1 in ((c.y-e.y,min(c.y+e.y,-300)),(max(c.y-e.y,300),c.y+e.y)):
            if y1-y0>.1:
                t=transform((c.x,(y0+y1)/2,c.z),(e.x*2,y1-y0,e.z*2))
                m=a.static_mesh_component.get_material(0)
                (decor if e.z<10 else colliders)[m.get_path_name()].append(t)
        assert actors.destroy_actor(a)

saved_rooms=[]
expected_pictures=defaultdict(int)
for key,row in data.items():
    deck=int(key)
    assert deck!=10 and deck!=11
    floor,height=row['floor'],row['height']
    group=f'{base}/Deck {deck:02d}'
    accent=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBand'+colors[deck])
    assert accent
    colliders=defaultdict(list)
    décor=defaultdict(list)
    open_spine(group,deck,row,colliders,décor)
    for entry in row['walls']:
        (x0,y0),(x1,y1)=entry['segment']
        x,y=(x0+x1)*50,(y0+y1)*50
        length=math.hypot(x1-x0,y1-y0)*100
        angle=math.atan2(y1-y0,x1-x0)
        yaw=math.degrees(angle)
        bottom=210 if entry['lintel'] else 0
        colliders[wall.get_path_name()].append(transform((x,y,floor+(height+bottom)/2),(length,BULKHEAD_CM,height-bottom),yaw))
        if entry['band']:
            for side in (-1,1):
                décor[accent.get_path_name()].append(transform(
                    (x-side*(BULKHEAD_CM/2+.8)*math.sin(angle),y+side*(BULKHEAD_CM/2+.8)*math.cos(angle),floor+103),(length,1,8),yaw))
    for x0,y0,x1,y1 in row['ceilings']:
        décor[trim.get_path_name()].append(transform(((x0+x1)*50,(y0+y1)*50,floor+height+3),
            ((x1-x0)*100,(y1-y0)*100,6)))
    for x,y in row['lights']:
        light(group,floor,x*100,y*100,1140,1080)
        décor[lens.get_path_name()].append(transform((x*100,y*100,floor+height-6),(100,16,5)))

    for room in row['rooms']:
        side=room['side']
        x,y=room_door(group,room,floor)
        décor[trim.get_path_name()].append(transform((x,y-side*10,floor+245),(225,4,40)))
        plaque(group,'Room identifier',room['code']+'\n'+room['name'].upper(),(x,y-side*13,floor+245),-side*90,9.5)
        saved_rooms.append(furnish(group,room,floor))
        x0,y0,x1,y1=room['bounds']
        light(group,floor,(x0+x1)*50,(y0+y1)*50,1450,940)

    for sign in row['signs']:
        side=sign['side']
        x,y=sign['x']*100,sign['y']*100
        frame=sign['frame']
        prefix=f'D{deck:02d}'
        wall_side='Port' if side<0 else 'Starboard'
        if frame:
            caption=f'{prefix}-F{frame:02d}-C'
            décor[trim.get_path_name()].append(transform((x,y-side*6,floor+257),(222,5,42)))
            plaque(group,'Frame identifier',caption,(x,y-side*10,floor+257),-side*90,15)
            source=root/f'ArtSource/UI/DeckPlans/{prefix}-F{frame:02d}.png'
            material=ensure_picture(source)
            picture(group,caption+' frame plan',material,x,y-side*10,floor+178,side,115,1920/1700)
            expected_pictures[material]+=1
            if frame not in (1,5,10):
                continue
            map_x=x+195
            # Directory displays sit beside the corresponding miniature.
            if not any(
                abs(seg['segment'][0][1]-sign['y'])<.002 and abs(seg['segment'][1][1]-sign['y'])<.002
                and min(v[0] for v in seg['segment'])<map_x/100-1.15
                and max(v[0] for v in seg['segment'])>map_x/100+1.15
                for seg in row['walls'] if seg['band']):
                continue
        else:
            map_x=x
        master=ensure_picture(root/f'ArtSource/UI/DeckPlans/{prefix}-{wall_side}Wall.png')
        picture(group,prefix+' deck directory',master,map_x,y-side*10,floor+187,side,220,16/9)
        expected_pictures[master]+=1

    for material,items in colliders.items():
        batch(group,'Deck pack wall instances',assets.load_asset(material),items,True)
    for material,items in décor.items():
        batch(group,'Deck pack finish instances',assets.load_asset(material),items)
    unreal.log(f'ORION_DECK_PACK_INSTALLED {deck} rooms={len(row["rooms"])} wall_runs={len(row["walls"])}')

assert levels.save_current_level()
export_layout(start)
live=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
living=live.get_editor_property('officer_quarters')
for cls,location in saved_rooms:
    assert any(p.get_editor_property('room_class')==cls and
               (p.get_editor_property('transform').translation-location).length()<1 for p in living)
groups=live.get_editor_property('mesh_groups')
for material,count in expected_pictures.items():
    matched=[g for g in groups if material in g.get_editor_property('materials')]
    assert sum(len(g.get_editor_property('transforms')) for g in matched)==count
    assert all(not g.get_editor_property('walk_collision') for g in matched)
unreal.log(f'ORION_DECK_PACKS_SAVED decks={len(data)} rooms={len(saved_rooms)} pictures={sum(expected_pictures.values())} retired={len(to_remove)}')
unreal.SystemLibrary.quit_editor()
