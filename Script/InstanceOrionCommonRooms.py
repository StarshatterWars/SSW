"""Instance rec lounges and shared mess furnishings without changing their shells."""
from collections import defaultdict
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
destination = '/Game/Models/Orion/Quarters'
folder = 'Orion reusable common and rec rooms'
groups = defaultdict(list)
scene = actors.get_all_level_actors()
for actor in scene:
    if not isinstance(actor, unreal.StaticMeshActor):
        continue
    mesh_component = actor.static_mesh_component
    if not mesh_component.static_mesh:
        continue
    path = str(actor.get_folder_path()).split('/')
    label = actor.get_actor_label()
    point = actor.get_actor_location()
    if len(path) >= 3 and path[0] in ('Orion recreation lounge furnishings', 'Orion recreation games'):
        side = path[2].split()[0]
        if side in ('Port', 'Starboard'):
            groups[('Rec Lounge', path[1], side)].append(actor)
    elif path[0] == 'Orion accommodations' and label in ('Mess table','Mess seat','Mess serving counter'):
        deck = min(((10,185.825),(11,-234.175),(12,-654.175)),key=lambda d:abs(d[1]-point.z))[0]
        groups[('Common Mess', f'Deck {deck}', 'Port' if point.y < 0 else 'Starboard')].append(actor)
    elif path[0] == 'Orion accommodation infill' and (
            label.startswith(('Crew mess ', 'Officers mess ')) and
            label.endswith(('dining table','dining chair','serving counter'))):
        deck = min(((10,185.825),(11,-234.175),(12,-654.175)),key=lambda d:abs(d[1]-point.z))[0]
        groups[('Common Mess', f'Deck {deck}', 'Port' if point.y < 0 else 'Starboard')].append(actor)


def make_blueprint(kind, layout):
    name = 'BP_OrionRecLounge' if kind == 'Rec Lounge' else 'BP_OrionCommonMess'
    path = f'{destination}/{name}'
    if assets.does_asset_exist(path):
        return unreal.load_class(None, f'{path}.{name}_C')
    factory = unreal.BlueprintFactory()
    factory.set_editor_property('parent_class', unreal.OrionOfficerQuarters)
    blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, destination, unreal.Blueprint, factory)
    assert blueprint
    unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    cls = blueprint.generated_class()
    defaults = unreal.get_default_object(cls)
    defaults.modify()
    defaults.set_editor_property('has_monitor', False)
    defaults.set_editor_property('furnishings', layout)
    assert assets.save_loaded_asset(blueprint, False)
    return cls


def placement(actor, origin):
    component = actor.static_mesh_component
    prop = unreal.OrionQuarterProp()
    prop.set_editor_property('mesh', component.static_mesh)
    prop.set_editor_property('transform',
        unreal.MathLibrary.make_relative_transform(component.get_world_transform(), origin))
    prop.set_editor_property('materials', [component.get_material(i) for i in range(component.get_num_materials())])
    prop.set_editor_property('collision', component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION)
    return prop


if groups:
    assert sum(key[0]=='Rec Lounge' for key in groups)==4
    assert sum(key[0]=='Common Mess' for key in groups)>=4
    classes = {}
    for (kind, deck, side), props in sorted(groups.items()):
        anchor = unreal.Vector(0,0,0)
        for actor in props:
            anchor += actor.get_actor_location()
        anchor /= len(props)
        origin = unreal.Transform(location=anchor)
        layout = [placement(actor, origin) for actor in props]
        if kind not in classes:
            classes[kind] = make_blueprint(kind, layout)
        room = actors.spawn_actor_from_class(classes[kind], anchor)
        room.set_actor_label(f'{deck} {side} {kind}')
        room.set_folder_path(unreal.Name(folder))
        room.set_editor_property('has_monitor', False)
        room.set_editor_property('furnishings', layout)
        room.rebuild_furnishings()
        assert len(room.get_editor_property('furnishings')) == len(props)
        for actor in reversed(props):
            assert actors.destroy_actor(actor)

assert levels.save_current_level()
export_layout(start)
layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
rooms = layout.get_editor_property('officer_quarters')
from collections import Counter
counts = Counter(row.get_editor_property('room_class').get_name() for row in rooms)
assert counts['BP_OrionRecLounge_C']==4 and counts['BP_OrionCommonMess_C']>=4, counts
unreal.log(f'ORION_REC_AND_COMMON_ROOMS_BAKED {dict(counts)}')
