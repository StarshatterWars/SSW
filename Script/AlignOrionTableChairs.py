"""Align Orion table seating from the mesh's actual forward axis on the shared room layouts."""
from collections import Counter
from math import atan2, cos, degrees, hypot, radians, sin
from pathlib import Path
import re
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)

# Measured from the backrests in the imported meshes, in Unreal local axes.
FRONT = {
    'SM_Chair_Dinning': 180,
    'SM_ChairV4': -90,
    'Fenris_CaptainsQuarters_Prop_OfficeChair01_001': -90,
    'SM_Chair': 0,
    'Chair': 0,
}
TABLE = re.compile(r'^(?:SM_(?:(?:Coffee)?Table_|OfficeDesk_V2|BedroomDeskV\d)|'
                   r'(?:SM_)?Poker_Table|Fenris_CaptainsQuarters_Prop_OfficeDesk01_)')
ROOM = re.compile(r'(?:Common Mess|Rec Lounge|officer quarters)', re.IGNORECASE)
stats = Counter()


def direction(mesh, transform, target):
    bounds = mesh.get_bounds()
    center = transform.transform_location(bounds.origin)
    vector = target - center
    yaw = degrees(atan2(vector.y, vector.x)) - FRONT[mesh.get_name()]
    # The asset pivot is offset from the occupied footprint. Keep the chair center fixed.
    rotation = unreal.Rotator(yaw=yaw)
    extent = transform.scale3d
    oriented = unreal.Transform(rotation=rotation, scale=extent)
    result = unreal.Transform(
        location=center - oriented.transform_location(bounds.origin), rotation=rotation, scale=extent)
    axis = radians(FRONT[mesh.get_name()])
    def agreement(frame):
        forward = frame.transform_location(unreal.Vector(cos(axis), sin(axis), 0)) - frame.translation
        return (forward.x * vector.x + forward.y * vector.y) / (
            hypot(forward.x, forward.y) * hypot(vector.x, vector.y))
    assert agreement(result) > .99
    stats['verified'] += 1
    assert (result.transform_location(bounds.origin) - center).length() < .01
    if agreement(transform) > .999:
        return None
    if agreement(transform) < -.75:
        stats['reversed'] += 1
    stats['adjusted'] += 1
    return result


def align(props, category):
    surfaces = []
    chairs = []
    for mesh, transform, writable in props:
        name = mesh.get_name()
        if name in FRONT or TABLE.match(name):
            box = mesh.get_bounds()
            center = transform.transform_location(box.origin)
            floor = transform.transform_location(box.origin - unreal.Vector(0, 0, box.box_extent.z)).z
            (chairs if name in FRONT else surfaces).append((mesh, transform, writable, center, floor))
    changed = False
    for mesh, transform, writable, center, floor in chairs:
        candidates = [q for _, _, _, q, base in surfaces if abs(base - floor) <= 35
                      and 35 <= hypot(q.x - center.x, q.y - center.y) <= 235]
        if not candidates:
            stats[category + '_no_table'] += 1
            continue
        # Each dining row is spaced wider than the ring of chairs at its own table.
        target = min(candidates, key=lambda q: hypot(q.x - center.x, q.y - center.y))
        replacement = direction(mesh, transform, target)
        stats[category] += 1
        if replacement is not None:
            writable(replacement)
            changed = True
    return changed


def edit_furnishings(obj, kind):
    rows = list(obj.get_editor_property('furnishings'))

    def set_transform(index, transform):
        row = rows[index]
        row.set_editor_property('transform', transform)
        rows[index] = row

    props = [(p.get_editor_property('mesh'), p.get_editor_property('transform'),
              lambda t, i=i: set_transform(i, t))
             for i, p in enumerate(rows) if p.get_editor_property('mesh')]
    if not align(props, kind):
        return False
    obj.modify()
    obj.set_editor_property('furnishings', rows)
    return True


assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
seen = set()
for room in scene:
    if not isinstance(room, unreal.OrionOfficerQuarters) or not ROOM.search(room.get_actor_label()):
        continue
    category = 'mess' if 'Common Mess' in room.get_actor_label() else 'other_room'
    cls = room.get_class()
    if cls not in seen:
        seen.add(cls)
        defaults = unreal.get_default_object(cls)
        if edit_furnishings(defaults, 'template'):
            blueprint = assets.load_asset(cls.get_path_name().split('.')[0])
            assert assets.save_loaded_asset(blueprint, False)
    if edit_furnishings(room, category):
        room.rebuild_furnishings()

standalone = []
for actor in scene:
    if not isinstance(actor, unreal.StaticMeshActor) or actor.is_hidden_ed():
        continue
    mesh = actor.static_mesh_component.static_mesh
    if not mesh:
        continue
    label = actor.get_actor_label()
    if ('mess' not in label.lower() and 'inward-facing' not in label.lower()
            and 'poker' not in label.lower()):
        continue
    standalone.append((mesh, actor.get_actor_transform(),
                       lambda t, actor=actor: actor.set_actor_transform(t, False, True)))
align(standalone, 'standalone')

assert stats['mess'] >= 300 and stats['mess_no_table'] == 0, stats
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_TABLE_CHAIRS_ALIGNED {dict(stats)}')
