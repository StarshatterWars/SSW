"""Instance the repeated four-stall communal heads, with editable fixtures and door placements."""
from collections import defaultdict
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
destination = '/Game/Models/Orion/Quarters'
folder = 'Orion reusable communal heads'
parts = defaultdict(list)
toilets = []
for actor in scene:
    name = actor.get_actor_label()
    owner = str(actor.get_folder_path())
    if owner.startswith('Orion enlisted berthing/') and name in (
            'Head toilet', 'Shower fitting', 'Head stall partition', 'Head washbasin'):
        parts[owner].append(actor)
    if name == 'Head toilet':
        toilets.append((actor.get_actor_bounds(False)[0], owner))
def finish_prop(actor, frame):
    component = actor.static_mesh_component
    mesh = component.static_mesh
    prop = unreal.OrionQuarterProp()
    prop.set_editor_property('mesh', mesh)
    prop.set_editor_property('transform',
        unreal.MathLibrary.make_relative_transform(component.get_world_transform(), frame))
    prop.set_editor_property('materials', [component.get_material(i) for i in range(component.get_num_materials())])
    prop.set_editor_property('collision', component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION)
    return prop


def finish_door(actor, frame):
    leaf = actor.get_editor_property('leaf')
    door = unreal.OrionCabinetDoorPlacement()
    door.set_editor_property('mesh', leaf.static_mesh)
    door.set_editor_property('hinge', unreal.MathLibrary.make_relative_transform(actor.get_actor_transform(), frame))
    door.set_editor_property('leaf', unreal.MathLibrary.make_relative_transform(
        leaf.get_world_transform(), actor.get_actor_transform()))
    for name in ('swing_degrees', 'closed_collision_extent'):
        door.set_editor_property(name, actor.get_editor_property(name))
    return door


def transform_key(transform):
    p, q, s = transform.translation, transform.rotation, transform.scale3d
    return tuple(round(v, 3) for v in (p.x,p.y,p.z,q.x,q.y,q.z,q.w,s.x,s.y,s.z))


def blueprint_for(side, furnishings, doors):
    name = f'BP_OrionCommunalHead{side}'
    path = f'{destination}/{name}'
    blueprint = assets.load_asset(path) if assets.does_asset_exist(path) else None
    if not blueprint:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property('parent_class', unreal.OrionOfficerQuarters)
        blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, destination, unreal.Blueprint, factory)
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        defaults = unreal.get_default_object(blueprint.generated_class())
        defaults.modify()
        defaults.set_editor_property('has_monitor', False)
        defaults.set_editor_property('furnishings', furnishings)
        defaults.set_editor_property('interior_doors', doors)
        assert assets.save_loaded_asset(blueprint, False)
    return blueprint.generated_class()


def instance_heads():
    if not parts:
        assert sum(str(a.get_folder_path()) == folder for a in scene) == 23
        unreal.log('ORION_COMMUNAL_HEADS_ALREADY_INSTANCED')
        return
    assert len(parts) == 23 and all(len(group) == 13 for group in parts.values())

    door_groups = defaultdict(list)
    stall_points = []
    for actor in scene:
        if not actor.get_actor_label().startswith('Crew head / Fenris privacy door '):
            continue
        leaf = actor.get_editor_property('leaf')
        center = leaf.get_world_transform().transform_location(leaf.static_mesh.get_bounds().origin)
        point, owner = min(toilets, key=lambda entry: (entry[0] - center).length())
        assert (point - center).length() < 265
        stall_points.append((center, owner))
        if owner in parts:
            door_groups[owner].append(actor)
    assert len(door_groups) == 23 and all(len(group) == 4 for group in door_groups.values())

    for actor in scene:
        if actor.get_actor_label() != 'Crew stall privacy return':
            continue
        point = actor.get_actor_bounds(False)[0]
        center, owner = min(stall_points, key=lambda entry: (entry[0] - point).length())
        assert (center - point).length() < 130
        if owner in parts:
            parts[owner].append(actor)
    assert all(len(group) == 21 for group in parts.values())


    templates = {}
    placements = []
    for owner, members in sorted(parts.items()):
        fronts = sorted((a for a in members if a.get_actor_label() == 'Head toilet'),
                        key=lambda a: a.get_actor_location().x)
        center, extent = fronts[0].get_actor_bounds(False)
        position = unreal.Vector(center.x, center.y, center.z - extent.z)
        frame = unreal.Transform(location=position)
        furnishings = [finish_prop(a, frame) for a in members]
        doors = [finish_door(a, frame) for a in door_groups[owner]]
        side = owner.split('/')[2]
        assert side in ('Port', 'Starboard')
        prop_key = sorted((p.get_editor_property('mesh').get_path_name(),
                           tuple(m.get_path_name() if m else '' for m in p.get_editor_property('materials')),
                           transform_key(p.get_editor_property('transform')), p.get_editor_property('collision'))
                          for p in furnishings)
        door_key = sorted((transform_key(d.get_editor_property('hinge')), transform_key(d.get_editor_property('leaf')),
                           d.get_editor_property('swing_degrees')) for d in doors)
        key = (side, tuple(prop_key), tuple(door_key))
        placements.append((owner, position, key, furnishings, doors))

    for owner, position, key, furnishings, doors in placements:
        if key not in templates:
            side = key[0]
            variant = sum(k[0] == side for k in templates)
            templates[key] = blueprint_for(side + (str(variant + 1) if variant else ''), furnishings, doors)
        room = actors.spawn_actor_from_class(templates[key], position)
        assert room
        room.set_actor_label(f"Communal head {owner.split('/')[-1]} {key[0]}")
        room.set_folder_path(unreal.Name(folder))
        assert all(actors.destroy_actor(a) for a in parts[owner] + door_groups[owner])

    assert levels.save_current_level()
    export_layout(start)
    unreal.log(f'ORION_COMMUNAL_HEAD_INSTANCES rooms={len(placements)} templates={len(templates)} doors={len(placements)*4}')


instance_heads()
