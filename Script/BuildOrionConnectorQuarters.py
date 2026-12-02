"""Place reusable officer quarters along the checked Deck 11 connector."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
folder = 'Orion Deck 11 connector quarters'
pack = '/Game/SciFiOrionMarsLivingQuarters/Meshes/'
destination = '/Game/Models/Orion/Quarters'
cube = unreal.load_asset('/Engine/BasicShapes/Cube')
wall = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
floor = unreal.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
slate = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingLocatorDisplay')
assert cube and wall and floor and slate
deck = -234.1747139
stations = (20000., 24000., 32000., 40000.)
# Cross-sections of the imported hull at these stations leave over 200 m to each
# lateral edge. These rooms stop within 15 m of centerline.
blueprints = {}


def spawn(actor_class, label, location, yaw=0):
    actor = actors.spawn_actor_from_class(actor_class, unreal.Vector(*location), unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    return actor


def block(label, a, b, y0, y1, z0, z1, material, collision=True):
    y0, y1 = sorted((y0, y1))
    actor = spawn(unreal.StaticMeshActor, label, ((a+b)/2, (y0+y1)/2, (z0+z1)/2))
    actor.set_actor_scale3d(unreal.Vector((b-a)/100, (y1-y0)/100, (z1-z0)/100))
    component = actor.static_mesh_component
    component.set_static_mesh(cube)
    component.set_material(0, material)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    return actor


def prop(path, x, y, z, dimensions, collision=True, yaw=0):
    mesh = unreal.load_asset(path if path.startswith('/Game/') else pack + path)
    assert mesh, path
    bounds = mesh.get_bounds()
    e = bounds.box_extent
    scale = unreal.Vector(*(d / max(2 * size, 1.) for d, size in zip(dimensions, (e.x,e.y,e.z))))
    offset = unreal.Vector(bounds.origin.x*scale.x, bounds.origin.y*scale.y, bounds.origin.z*scale.z)
    center = unreal.Vector(x,y,z+dimensions[2]/2)
    transform = unreal.Transform(location=center-unreal.MathLibrary.rotate_angle_axis(offset,yaw,unreal.Vector(0,0,1)),
                                 rotation=unreal.Rotator(yaw=yaw), scale=scale)
    row = unreal.OrionQuarterProp()
    row.set_editor_property('mesh', mesh)
    row.set_editor_property('transform', transform)
    row.set_editor_property('collision', collision)
    return row


def room_class(junior):
    name = 'BP_OrionJuniorOfficerQuarters' if junior else 'BP_OrionSeniorOfficerQuarters'
    path = f'{destination}/{name}'
    if assets.does_asset_exist(path):
        blueprint = assets.load_asset(path)
        cls = unreal.load_class(None, f'{path}.{name}_C')
        defaults = unreal.get_default_object(cls)
        if len(defaults.get_editor_property('furnishings')) >= 8:
            return cls
    else:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property('parent_class', unreal.OrionOfficerQuarters)
        blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, destination, unreal.Blueprint, factory)
        assert blueprint
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        cls = blueprint.generated_class()
        defaults = unreal.get_default_object(cls)
    defaults.modify()
    defaults.set_editor_property('junior', junior)
    screen_scale = .25 if junior else .63
    defaults.set_editor_property('map_console',
        unreal.Transform(location=unreal.Vector(28,735,160 if junior else 207), rotation=unreal.Rotator(yaw=90),
                         scale=unreal.Vector(screen_scale,screen_scale,screen_scale)))
    loft = 0 if junior else 95
    furniture = [
        prop('BedroomMeshes/SM_BedFrameV001',-230,525+loft,0,(232,155,65)),
        prop('BedroomMeshes/SM_Mattress',-230,525+loft,61,(205,135,22),False),
        prop('BedroomMeshes/SM_BedroomPillow',-160,525+loft,80,(55,68,14),False),
        prop('BedroomMeshes/SM_BedroomCloset',-220,190,0,(160,63,225)),
        prop('/Game/OrionMarsOperations/Meshes/Furniture/SM_OfficeDesk_V2',28,700,0,(206,75,85)),
        prop('FurnitureMeshes/SM_Chair_Dinning',25,605,0,(55,56,92),True,90),
        prop('BedroomMeshes/SM_BathShowerSink',300,690,0,(62,55,85)),
        prop('BedroomMeshes/SM_BedroomToliet',300,810,0,(58,64,80),True,180),
    ]
    if not junior:
        furniture.extend([
            prop('FurnitureMeshes/SM_Sofa_LoveSeat_V008',-190,885,0,(205,83,88)),
            prop('FurnitureMeshes/SM_Table_B_Small',-175,795,0,(90,57,53)),
            prop('FurnitureMeshes/SM_Chair_Dinning',25,840,0,(55,56,92),True,180),
        ])
    if junior:
        def door(mesh, hinge, width, height, swing, collision):
            leaf = prop(mesh, width/2, 0, -height/2, (width, 5, height), False)
            row = unreal.OrionCabinetDoorPlacement()
            row.set_editor_property('hinge', unreal.Transform(location=unreal.Vector(*hinge)))
            row.set_editor_property('leaf', leaf.get_editor_property('transform'))
            row.set_editor_property('mesh', leaf.get_editor_property('mesh'))
            row.set_editor_property('swing_degrees', swing)
            if collision:
                row.set_editor_property('closed_collision_extent', unreal.Vector(width/2,3,height/2))
            return row
        defaults.set_editor_property('interior_doors', [
            door('BedroomMeshes/SM_BedroomClosetDoor_V02', (-298,226,112), 156, 218, 95., False),
            door('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_',
                 (228,620,105), 150, 210, -95., True),
        ])
    defaults.set_editor_property('furnishings', furniture)
    assert assets.save_loaded_asset(blueprint, False)
    assert len(defaults.get_editor_property('furnishings')) >= 8
    return cls


for actor in scene:
    if str(actor.get_folder_path()) == folder:
        assert actors.destroy_actor(actor)

for junior in (True, False):
    blueprints[junior] = room_class(junior)
    assert blueprints[junior]

for side in (-1,1):
    label = 'Deck 11 connector port wall' if side < 0 else 'Deck 11 connector starboard wall'
    original = [a for a in scene if a.get_actor_label() == label
                and a.get_actor_bounds(False)[1].x > 21000]
    if original:
        wall_actor, = original
        assert actors.destroy_actor(wall_actor)
    wall_start = 12100. if side < 0 else 12501.
    previous = wall_start
    for index, x in enumerate(stations,1):
        junior = index > 1
        y = side*300
        depth = 920 if junior else 1150
        half = 450 if junior else 590
        block('Deck 11 connector wall between officer doors', previous,x-95,y-8,y+8,deck,deck+358,wall)
        previous = x+95
        block('Officer quarters doorway header', x-95,x+95,y-8,y+8,deck+218,deck+358,wall)
        name = f'11-{"P" if side<0 else "S"}{index:02}'
        block('Officer quarters deck '+name,x-half,x+half,y,y+side*depth,deck-24,deck,floor)
        block('Officer quarters ceiling '+name,x-half,x+half,y,y+side*depth,deck+350,deck+368,floor)
        for edge in (x-half,x+half):
            block('Officer quarters side wall '+name,edge-8,edge+8,y,y+side*depth,deck,deck+352,wall)
        end = y+side*depth
        block('Officer quarters rear wall '+name,x-half,x+half,end-8,end+8,deck,deck+352,wall)
        head_inner = sorted((x+side*210,x+side*226))
        block('Private head privacy return '+name,*head_inner,y+side*620,end,deck,deck+290,wall)
        if junior:
            for a,b in ((378,half),):
                limits = sorted((x+side*a,x+side*b))
                block('Private head door jamb '+name,*limits,y+side*612,y+side*628,deck,deck+290,wall)
            limits = sorted((x+side*226,x+side*half))
            block('Private head door header '+name,*limits,y+side*612,y+side*628,deck+210,deck+290,wall)
        spawn(unreal.PersonnelSlidingDoor, 'Officer quarters bulkhead '+name,(x,y,deck+105))
        block('Officer quarters plate '+name,x+118,x+280,y-side*13,y-side*8,
              deck+155,deck+187,slate,False)
        plate = spawn(unreal.TextRenderActor,'Officer quarters plate text',
                      (x+199,y-side*14,deck+171),-side*90)
        text = plate.get_component_by_class(unreal.TextRenderComponent)
        text.set_text(('JUNIOR ' if junior else 'SENIOR ')+name)
        text.set_world_size(14.)
        text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
        room = spawn(blueprints[junior], ('Junior' if junior else 'Senior')+' officer quarters '+name,
                     (x,y,deck),0 if side>0 else 180)
        defaults = unreal.get_default_object(blueprints[junior])
        if not room.get_editor_property('furnishings'):
            for key in ('junior','map_console','interior_doors','furnishings'):
                room.set_editor_property(key, defaults.get_editor_property(key))
            room.rebuild_furnishings()
        assert len(room.get_editor_property('furnishings')) >= 8
        light = spawn(unreal.PointLight,'Officer quarters light '+name,(x,y+side*430,deck+323))
        lamp = light.get_component_by_class(unreal.PointLightComponent)
        lamp.set_intensity(750.)
        lamp.set_attenuation_radius(700.)
        lamp.set_cast_shadows(False)
    block('Deck 11 connector wall beyond officer doors',previous,57000.,side*300-8,side*300+8,deck,deck+358,wall)

for actor in scene:
    if isinstance(actor, unreal.OrionReadyRoomTerminal):
        label = actor.get_actor_label()
        if label.endswith(' / System map 2') and 'Command stateroom' not in label:
            actor.set_editor_property('screen', unreal.OrionReadyRoomScreen.REGION)
assert levels.save_current_level()
export_layout(start)
layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
assert len(layout.get_editor_property('officer_quarters')) == 8
unreal.log('ORION_OFFICER_QUARTERS_BAKED junior=6 senior=2')
