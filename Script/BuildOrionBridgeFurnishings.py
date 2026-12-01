"""Furnish Orion's main bridge and the open command gallery above it."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
ROOT = 'Orion bridge furnishings'
PACK = '/Game/OrionMarsOperations'
FENRIS = '/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Bridge/'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)

def asset(path):
    result = assets.load_asset(path)
    assert result, path
    return result

desk = asset(PACK + '/Meshes/Furniture/SM_OfficeDesk_V2')
chair = asset(PACK + '/Meshes/Furniture/SM_ChairV4')
monitor = asset(FENRIS + 'Fenris_Bridge_Prop_Monitor02_001')
tablet = asset(PACK + '/Meshes/Furniture/SM_TabletComputer')
for actor in actors.get_all_level_actors():
    folder = str(actor.get_folder_path())
    if folder == ROOT or folder.startswith(ROOT + '/'):
        assert actors.destroy_actor(actor)

def spawn(cls, section, label, point, rotation):
    actor = actors.spawn_actor_from_class(cls, point, rotation)
    assert actor, label
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(f'{ROOT}/{section}'))
    return actor

def mesh_actor(section, label, mesh, point, rotation, scale, collision):
    actor = spawn(unreal.StaticMeshActor, section, label, point, rotation)
    actor.set_actor_scale3d(scale)
    component = actor.static_mesh_component
    component.set_static_mesh(mesh)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    return actor

def fitted(section, label, mesh, center, dimensions, yaw, collision=True):
    bounds = mesh.get_bounds()
    extent = bounds.box_extent
    scale = unreal.Vector(*(size / (2 * axis) for size,axis in zip(
        dimensions, (extent.x, extent.y, extent.z))))
    origin = unreal.Vector(bounds.origin.x * scale.x, bounds.origin.y * scale.y,
                           bounds.origin.z * scale.z)
    offset = unreal.MathLibrary.rotate_angle_axis(origin, yaw, unreal.Vector(0,0,1))
    return mesh_actor(section, label, mesh, unreal.Vector(*center) - offset,
                      unreal.Rotator(yaw=yaw), scale, collision)

def station(section, index, x, y, heading):
    # Heading points from the seated operator toward the desk.
    rotation = unreal.Rotator(yaw=heading)
    forward = unreal.MathLibrary.get_forward_vector(rotation)
    center = unreal.Vector(x*100,y*100,16560)
    def place(name, mesh, offset, height, dimensions, yaw, collision=True):
        p = center + forward * offset
        fitted(section, f'{section} {index:02d} {name}', mesh,
               (p.x,p.y,p.z+height), dimensions, yaw, collision)
    place('desk', desk, 0, 42, (218,85,84), heading-90)
    place('chair', chair, -96, 50, (62,62,100), heading)
    place('monitor', monitor, 25, 112, (78,30,56), heading-90, False)
    place('tablet', tablet, -23, 86, (32,23,4), heading-90, False)

for i, x in enumerate((54.,58.,62.,66.,70.,74.), 1):
    station('Port bridge stations', i, x, -17.5, -90)
    station('Starboard bridge stations', i, x, 17.5, 90)
for i, y in enumerate((-15.,-11.5,-8.,-4.5,4.5,8.,11.5,15.), 1):
    station('Aft bridge stations', i, 77.5, y, 0)

# Bake the pack blueprint's tabletop assembly with original transforms and material slots.
# The native Orion layout supports static meshes, so the Blueprint is only used as a source.
path = PACK + '/Blueprints/BP_OpsMapTable.BP_OpsMapTable_C'
blueprint = unreal.load_class(None, path)
assert blueprint, path
source = actors.spawn_actor_from_class(blueprint, unreal.Vector(0,0,600000))
table_origin = unreal.Vector(7850,0,17360)
parts = []
try:
    for component in source.get_components_by_class(unreal.StaticMeshComponent):
        mesh = component.get_editor_property('static_mesh')
        if not mesh or component.get_editor_property('hidden_in_game') or not component.is_visible():
            continue
        name = mesh.get_name()
        if name.startswith('SM_OpsTableHood'):
            continue
        transform = unreal.MathLibrary.make_relative_transform(
            component.get_world_transform(), source.get_actor_transform())
        actor = mesh_actor('Command deck', f'Operations table / {component.get_name()}', mesh,
                           table_origin + transform.translation, unreal.MathLibrary.quat_rotator(transform.rotation),
                           transform.scale3d, name in ('SM_OpsTableBase','SM_OpsTableSides'))
        dest = actor.static_mesh_component
        for i in range(component.get_num_materials()):
            material = component.get_material(i)
            if material and not isinstance(material, unreal.MaterialInstanceDynamic):
                dest.set_material(i, material)
        parts.append(name)
finally:
    assert actors.destroy_actor(source)
assert 'SM_OpsTableBase' in parts and 'SM_OpsTableSides' in parts, parts

for section,x,y,z,radius,power in (
    ('Port bridge stations',60,-16,170.2,1400,4200),
    ('Port bridge stations',72,-16,170.2,1400,4200),
    ('Starboard bridge stations',60,16,170.2,1400,4200),
    ('Starboard bridge stations',72,16,170.2,1400,4200),
    ('Aft bridge stations',78,-7.5,170.2,1200,3200),
    ('Aft bridge stations',78,7.5,170.2,1200,3200),
    ('Command deck',78.5,0,177.6,1150,2400),
):
    light = spawn(unreal.PointLight,section,section + ' work light',
                  unreal.Vector(x*100,y*100,z*100),unreal.Rotator())
    component = light.get_component_by_class(unreal.PointLightComponent)
    component.set_intensity(power)
    component.set_attenuation_radius(radius)
    component.set_cast_shadows(False)

section = 'Bridge holo projector'
sphere = asset('/Engine/BasicShapes/Sphere')
base = asset('/Engine/BasicShapes/Cylinder')
steel = asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
holo = asset(PACK + '/Materials/MI_HologramTable')
pedestal = fitted(section,'Holo projector pedestal',base,(4900,0,16602),(270,270,84),0)
pedestal.static_mesh_component.set_material(0,steel)
glass = asset(FENRIS + 'Fenris_Bridge_HoloProjector_Glass')
bounds = glass.get_bounds()
scale = unreal.Vector(2.1,2.1,2.1)
projector_face = unreal.Vector(4900,0,16645) - bounds.origin * 2.1
mesh_actor(section,'Fenris holo projector glass',glass,projector_face,unreal.Rotator(),scale,False)
globe = fitted(section,'Holographic stellar globe',sphere,(4900,0,16794),(280,280,280),0,False)
globe.static_mesh_component.set_material(0,holo)

screens = {
    'Radar': unreal.OrionReadyRoomScreen.BRIDGE_RADAR,
    'Flight ops': unreal.OrionReadyRoomScreen.BRIDGE_FLIGHT_OPS,
    'System map': unreal.OrionReadyRoomScreen.SYSTEM,
    'Sector map': unreal.OrionReadyRoomScreen.REGION,
    'Order of battle': unreal.OrionReadyRoomScreen.SECTOR_OOB,
    'Systems': unreal.OrionReadyRoomScreen.BRIDGE_SYSTEMS,
    'Weapons': unreal.OrionReadyRoomScreen.BRIDGE_WEAPONS,
    'Damage': unreal.OrionReadyRoomScreen.BRIDGE_DAMAGE,
    'Sensors': unreal.OrionReadyRoomScreen.BRIDGE_SENSORS,
}

for section,x,deck in (('Command deck',81.5,173.6),('Aft bridge stations',81.5,165.6)):
    for y,(name,mode) in zip((-18.,-13.5,-9.,-4.5,0.,4.5,9.,13.5,18.),screens.items()):
        display = spawn(unreal.OrionReadyRoomTerminal,section,f'{section} / {name} display',
                        unreal.Vector(x*100,y*100,(deck+3.12)*100),unreal.Rotator())
        display.set_editor_property('screen',mode)
        display.set_editor_property('display_only',True)

for x,y,deck,yaw,location,directions in (
    (104.,7.76,165.6,90,'DECK 2 / BRIDGE APPROACH','BRIDGE: FORWARD\nLIFT AND OFFICES: AFT'),
    (122.,-7.76,165.6,-90,'DECK 2 / DORSAL CONNECTOR','BRIDGE: FORWARD\nOPS MEZZANINE: VIA LIFT'),
    (81.5,23.,173.6,0,'DECK 1 / COMMAND GALLERY','OPERATIONS TABLE: CENTER\nBRIDGE STAIRS: AFT'),
    (133.,2.73,-2.341747139,90,'DECK 11 / BRIDGE LIFT','BRIDGE: VIA LIFT\nCREW SERVICES: AFT'),
    (625.,2.73,-2.341747139,90,'DECK 11 / OPS APPROACH','OPS MEZZANINE: AFT\nBRIDGE LIFT: FORWARD'),
    (625.,-7.36,38.,-90,'DECK 7 / CENTRAL','TRAINING AND SUPPLY\nCREW STAIRS: STARBOARD'),
):
    display = spawn(unreal.DirectionalPanelActor,'Wayfinding',location,
                    unreal.Vector(x*100,y*100,(deck+2.67)*100),unreal.Rotator(yaw=yaw))
    display.set_actor_scale3d(unreal.Vector(.48,.48,.48))
    display.set_editor_property('wayfinding_pages',[unreal.Text(location),unreal.Text(directions)])

assert levels.save_current_level()
unreal.log(f'ORION_BRIDGE_FURNISHED stations=20 displays=18 operations_table_parts={len(parts)}')
