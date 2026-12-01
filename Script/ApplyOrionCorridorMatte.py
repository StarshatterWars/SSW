"""Apply the Orion matte steel finish to walkable corridor wall surfaces."""
from math import ceil
import re

import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
MATTE = '/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel'
WALL_LABEL = re.compile(
    r'(?:corridor|passage|hallway|catwalk|stair|concourse|crossover|aisle|connector|circulation|shaft)'
    r'.*?(?:wall|bulkhead|closure|enclosure|cladding|partition|jamb|end cap|facing|collider)'
    r'|hall-to-room wall|hall inboard collider|hall end cap|orion wall detail'
    r'|orion room-side panel|inboard wall end cladding|existing upper room doorway return'
    r'|central rooms rear wall|outboard backing|core deck 3 (?:east|west) shaft guard'
    r'|cabin entry partition|entry partition|stair inboard enclosure|stair end enclosure'
    r'|stair bypass guard|junction (?:aft|inboard|outboard) guard'
    r'|deck 7 / .*?(?:room|training|distribution) doorway (?:return|header)',
    re.IGNORECASE,
)
KEEP_LABEL = re.compile(
    r'glass|glazing|window pane|monitor|display|sign |paint panel|cable|conduit|light|pipe|'
    r'floor|ceiling|roof|tread|lift gate|door leaf|sliding door|light strip|window backing',
    re.IGNORECASE,
)

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
matte = assets.load_asset(MATTE)
cube = assets.load_asset('/Engine/BasicShapes/Cube')
lens = assets.load_asset('/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens')
assert matte and cube and lens

LIGHT_FOLDER = 'Orion corridor center lighting'


def spawn(cls, name, x, y, z):
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(x,y,z))
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(LIGHT_FOLDER))
    return actor


def strip(x,y,z,along_x):
    fixture = spawn(unreal.StaticMeshActor,'Corridor center ceiling strip',x,y,z-4)
    fixture.set_actor_scale3d(unreal.Vector(1.18,.25,.06) if along_x else unreal.Vector(.25,1.18,.06))
    mesh = fixture.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(cube)
    mesh.set_material(0,lens)
    mesh.set_collision_profile_name('NoCollision')
    mesh.set_cast_shadow(False)
    lamp = spawn(unreal.PointLight,'Corridor center light',x,y,z-19)
    component = lamp.get_component_by_class(unreal.PointLightComponent)
    component.set_editor_property('intensity_units', unreal.LightUnits.LUMENS)
    component.set_intensity(520.)
    component.set_attenuation_radius(960.)
    component.set_source_radius(14.)
    component.set_cast_shadows(False)


def route(actor, label):
    center, extent = actor.get_actor_bounds(False)
    x,y,z = center.x, center.y, center.z + extent.z
    along_x, half = extent.x >= extent.y, max(extent.x,extent.y)
    if 'habitation deck' in label or 'infill deck wing' in label:
        return 63450., y, z + (360. if 'habitation' in label else 322.), False, extent.y
    if re.search(r'forward windows / (port|starboard) deck [12] deck slab',label):
        return x, 17675. if y>0 else -17675., z+319., True, extent.x
    if 'dorsal center aisle' in label:
        return x,y,17015.,along_x,half
    if 'catwalk deck' in label:
        return x,y,215.,along_x,half
    if 'outboard passage deck' in label:
        return x,y,z+362.,along_x,half
    if 'central corridor floor' in label:
        return x,0.,z+346.,True,extent.x
    if re.search(r'(?:approach|main|transverse|central) corridor floor|through-passage floor collision|crew junction floor',label):
        return x,y,z+(360. if label.startswith('deck 7 /') else 340.),along_x,half
    return None

matched = 0
routes = []
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == LIGHT_FOLDER:
        assert actors.destroy_actor(actor)
        continue
    if not isinstance(actor, unreal.StaticMeshActor):
        continue
    label = actor.get_actor_label()
    path = route(actor,label.lower())
    if path:
        routes.append(path)
    if not WALL_LABEL.search(label) or KEEP_LABEL.search(label):
        continue
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    for index in range(component.get_num_materials()):
        current = component.get_material(index)
        if current and re.search(r'glass|glazing|lens|emissive',current.get_name(),re.IGNORECASE):
            continue
        if current != matte:
            component.set_material(index, matte)
        assert component.get_material(index) == matte, label
        matched += 1

assert matched > 150, matched
points = []
for x,y,z,along_x,half in routes:
    count = max(1,ceil(2*half/850.))
    for index in range(count):
        offset = (index+.5)*2*half/count-half
        point = (x+offset,y,z) if along_x else (x,y+offset,z)
        if any(sum((a-b)**2 for a,b in zip(point,previous)) < 310**2 for previous in points):
            continue
        strip(*point,along_x)
        points.append(point)
assert len(points)>50,len(points)
assert levels.save_current_level()
unreal.log(f'ORION_CORRIDOR_MATTE_SAVED slots={matched} paths={len(routes)} fixtures={len(points)}')
