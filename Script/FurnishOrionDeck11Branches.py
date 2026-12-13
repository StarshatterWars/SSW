"""Replace the old Deck 11 crew-room dressing and fit six reusable branch room types."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout
from DressOrionOfficerInteriorWalls import dress_walls

FOLDER = 'Orion Deck 11 room prefabs'
DEST = '/Game/Models/Orion/Quarters'
FENRIS = '/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/'
LIVING = '/Game/SciFiOrionMarsLivingQuarters/Meshes/'
OPS = '/Game/OrionMarsOperations/Meshes/'
CRATE = '/Game/ScifiInteriorBundle/ScifiInteriorPack/Meshes/SM_Crate_B'
BUNK = FENRIS+'CrewQuarters/Fenris_CrewQuarters_Prop_BunkBed01'
BED = FENRIS+'Medbay/Fenris_Medbay_Prop_MedBed01_002'
CABINET = FENRIS+'Medbay/Fenris_Medbay_Prop_Furniture01_001'
LOCKER = LIVING+'BedroomMeshes/SM_BedroomCloset'
DESK = OPS+'Furniture/SM_OfficeDesk_V2'
CHAIR = LIVING+'FurnitureMeshes/SM_Chair_Dinning'
TOILET = OPS+'Bathroom/SM_Toilet'
SINK = LIVING+'BedroomMeshes/SM_BathShowerSink'
PANEL = LIVING+'BedroomMeshes/SM_BedroomWallPanel'
DECK_Z = -234.1747139
ROOM_CODES = {'CREW BERTHS':'CB', 'CREW SUPPORT':'CS', 'COMMUNAL HEAD':'CH',
              'LOCKER ROOM':'LR', 'MEDBAY':'MB', 'MEDICAL STORES':'MS'}
CODE_TYPES = {code:room for room,code in ROOM_CODES.items()}


def fitted_prop(path, x, y, z, dx, dy, dz, yaw=0, material=None):
    assert abs(x)+dx/2 <= 400 and 0 <= y-dy/2 and y+dy/2 <= 1000, (path,x,y)
    assert abs(x)-dx/2 >= 130, (path,'intrudes on the 2.6 m aisle')
    mesh = unreal.load_asset(path)
    assert mesh, path
    bounds = mesh.get_bounds()
    sx,sy = (dy,dx) if yaw%180 == 90 else (dx,dy)
    e = bounds.box_extent
    scale = unreal.Vector(sx/(2*e.x),sy/(2*e.y),dz/(2*e.z))
    transform = unreal.Transform(rotation=unreal.Rotator(yaw=yaw),scale=scale)
    transform.translation = unreal.Vector(x,y,z+dz/2)-transform.transform_location(bounds.origin)
    prop = unreal.OrionQuarterProp()
    prop.set_editor_property('mesh',mesh)
    prop.set_editor_property('transform',transform)
    prop.set_editor_property('collision',True)
    if material:
        prop.set_editor_property('materials',[material]*len(mesh.get_editor_property('static_materials')))
    return prop


def room_classes():
    matte = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
    prop = fitted_prop
    definitions = {
        'CREW BERTHS': [prop(BUNK,side*274,y,0,110,222,192,90 if side<0 else -90)
                        for side in (-1,1) for y in (310,580,820)],
        'CREW SUPPORT': [prop(DESK,side*265,y,0,145,75,84,180)
                         for side in (-1,1) for y in (350,700)]
                        +[prop(CHAIR,side*265,y-82,0,53,55,95)
                          for side in (-1,1) for y in (350,700)],
        'COMMUNAL HEAD': [prop(TOILET,x,790,0,60,70,77,180) for x in (-270,270)]
                         +[prop(SINK,x,330,0,65,56,88) for x in (-285,285)]
                         +[prop(PANEL,x,790,0,15,200,220,90,matte) for x in (-174,174)],
        'LOCKER ROOM': [prop(LOCKER,side*290,y,0,90,145,215,side*90)
                        for side in (-1,1) for y in (270,490,710,870)],
        'MEDBAY': [prop(BED,side*248,y,0,113,224,123,180)
                   for side in (-1,1) for y in (325,665)]
                  +[prop(CABINET,x,873,0,135,62,180) for x in (-258,258)],
        'MEDICAL STORES': [
            prop('/Game/Models/Orion/RoomEquipment/SM_OrionServiceRack',
                 side*330,y,0,115,145,190,-90*side)
            for side in (-1,1) for y in (230,420,610)
        ] + [
            prop('/Game/Models/Orion/RoomEquipment/SM_OrionFlightMaintenanceBench',
                 -325,810,0,130,155,95,90),
            prop('/Game/Models/Orion/Medbay/SM_OrionIsolationControlPanel',
                 335,807,96,80,48,56,-90),
        ],
    }
    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    result = {}
    for room, furnishings in definitions.items():
        name = 'BP_OrionDeck11'+room.title().replace(' ','')
        path = f'{DEST}/{name}'
        blueprint = assets.load_asset(path) if assets.does_asset_exist(path) else None
        if not blueprint:
            factory = unreal.BlueprintFactory()
            factory.set_editor_property('parent_class',unreal.OrionOfficerQuarters)
            blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name,DEST,unreal.Blueprint,factory)
            assert blueprint
            unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        defaults = unreal.get_default_object(blueprint.generated_class())
        if not defaults.get_editor_property('furnishings'):
            defaults.modify()
            defaults.set_editor_property('has_monitor',False)
            defaults.set_editor_property('furnishings',furnishings)
            assert assets.save_loaded_asset(blueprint,False)
        result[room] = (blueprint.generated_class(),furnishings)
    return result


def clear_old_rooms(actors):
    retired = 0
    for actor in actors.get_all_level_actors():
        folder = str(actor.get_folder_path())
        label = actor.get_actor_label()
        point = actor.get_actor_location()
        if folder == FOLDER:
            assert actors.destroy_actor(actor)
            continue
        if not (34000 < point.x < 63700 and abs(point.y)>390 and DECK_Z-20 <= point.z <= DECK_Z+395):
            continue
        old_room = (folder.startswith(('Orion officer accommodation wings/Deck 11/',
                                      'Orion enlisted berthing/Deck 11/'))
                    or (folder in ('Orion accommodations','Orion crew head stall doors') and point.x>60500)
                    or folder.startswith('Orion accommodation infill')
                    or (folder == 'Orion reusable common and rec rooms' and label.startswith('Deck 11 '))
                    or (folder == 'Orion berth maps and Ops seats' and label.startswith('Deck 11 / Cabin')))
        if not old_room:
            continue
        # This removal is confined to the retired crew rooms. Keep decking, overhead, stair
        # structure, and the new portal frame so the accessible corridor stays enclosed.
        lower = label.lower()
        if any(token in lower for token in (' deck',' ceiling',' stair','landing','walkway','cross passage','crossover','corridor')):
            continue
        assert actors.destroy_actor(actor)
        retired += 1
    unreal.log(f'ORION_LEGACY_CREW_ROOM_PARTS_REMOVED count={retired}')


def furnish_branches():
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    clear_old_rooms(actors)
    classes = room_classes()
    count = 0
    for panel in actors.get_all_level_actors():
        if not isinstance(panel,unreal.OrionCorridorPanel):
            continue
        label = str(panel.get_editor_property('door_label'))
        tags = list(panel.get_editor_property('tags'))
        tag = next((str(item)[len('OrionRoomType.'):] for item in tags
                    if str(item).startswith('OrionRoomType.')), None)
        room_type = CODE_TYPES.get(tag) if tag else label
        if room_type not in classes:
            continue
        code = ROOM_CODES[room_type]
        point = panel.get_actor_location()
        assert abs(abs(point.y)-2408)<25, point
        side = 1 if point.y>0 else -1
        letter = 'P' if side<0 else 'S'
        identity = f'11-{letter}-{code}01'
        if not tag:
            panel.set_editor_property('tags',tags+[unreal.Name('OrionRoomType.'+code)])
        panel.set_editor_property('door_label',f'{identity}  {room_type}')
        cls, furnishings = classes[room_type]
        room = actors.spawn_actor_from_class(cls,unreal.Vector(point.x,side*2400,DECK_Z),
                                             unreal.Rotator(yaw=0 if side>0 else 180))
        assert room
        room.set_actor_label(f'{identity} / {room_type}')
        room.set_folder_path(unreal.Name(FOLDER))
        room.set_editor_property('tags',[unreal.Name('OrionRoomType.'+code)])
        room.set_editor_property('has_monitor',False)
        if not room.get_editor_property('furnishings'):
            room.set_editor_property('furnishings',furnishings)
        assert room.get_editor_property('furnishings')
        room.rebuild_furnishings()
        count += 1
    assert count == 12, count
    dress_walls()
    unreal.log(f'ORION_DECK11_ROOM_PREFABS_FITTED rooms={count} types={len(classes)}')


if __name__ in ('__main__','<run_path>'):
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
    start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
    assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
    furnish_branches()
    assert levels.save_current_level()
    export_layout(start)
