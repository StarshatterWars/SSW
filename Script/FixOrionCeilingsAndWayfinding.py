"""Remove overlapping ceiling faces and mount Orion wayfinding on solid walls."""
from collections import defaultdict
from math import cos, radians, sin
from pathlib import Path
import re
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
walls = []
ceilings = []
tiles = []
square = defaultdict(list)

for actor in scene:
    label = actor.get_actor_label().lower()
    if label.startswith('square wayfinding '):
        square[label].append(actor)
    if not isinstance(actor, unreal.StaticMeshActor):
        continue
    comp = actor.static_mesh_component
    mesh = comp.get_editor_property('static_mesh')
    if not mesh or actor.is_hidden_ed():
        continue
    p, e = actor.get_actor_bounds(False)
    if mesh.get_name() == 'SM_Ceiling_B_4x4' and 'ready room ceiling tile' in label:
        tiles.append(actor)
    elif mesh.get_name() == 'Cube' and re.search(r'ceiling|roof', label) and not re.search(
            r'light|fixture|strip|lamp|conduit|collider|collision', label):
        if abs(actor.get_actor_rotation().pitch) < .01 and abs(actor.get_actor_rotation().roll) < .01:
            ceilings.append((actor, p, e))
    if (re.search(r'wall|partition|cladding|enclosure|bulkhead|return|shell', label)
            and not re.search(r'glass|window|door|ceiling|floor|collider|hidden|collision|trim', label)
            and e.z >= 115 and min(e.x, e.y) <= 55 and max(e.x, e.y) >= 75):
        walls.append((p, e))

for actor in scene:
    if not isinstance(actor, unreal.OrionCorridorSectionActor):
        continue
    section = actor.get_editor_property('section')
    if section.get_editor_property('use_existing_structure'):
        continue
    half_length, half_width, half_height = (
        section.get_editor_property(k) / 2 for k in ('length', 'width', 'height'))
    transform = actor.get_actor_transform()
    along_x = abs(cos(radians(actor.get_actor_rotation().yaw))) > .5
    extent = unreal.Vector(half_length if along_x else 6, 6 if along_x else half_length, half_height)
    for side in (-1, 1):
        walls.append((transform.transform_location(unreal.Vector(
            0, side * (half_width + 6), half_height)), extent))

assert len(tiles) == 182
tile_bounds = [a.get_actor_bounds(False) for a in tiles]
for actor, (_, extent) in zip(tiles, tile_bounds):
    # The authored 1.5 cm overlap across each seam puts both tiled faces at the same depth.
    # Trim to nominal pitch with a sub-millimetre reveal, keeping the tile on its grid center.
    scale = actor.get_actor_scale3d()
    local_x_along_world_y = abs(sin(radians(actor.get_actor_rotation().yaw))) > .5
    x, y = (extent.y, extent.x) if local_x_along_world_y else (extent.x, extent.y)
    # Use grid pitch to make this repair repeatable.
    p = actor.get_actor_location()
    row_pitch = min(abs(q.x - p.x) for q, _ in tile_bounds if abs(q.x - p.x) > 10)
    column_pitch = min(abs(q.y - p.y) for q, _ in tile_bounds if abs(q.y - p.y) > 10)
    pitch_x, pitch_y = (column_pitch, row_pitch) if local_x_along_world_y else (row_pitch, column_pitch)
    actor.set_actor_scale3d(unreal.Vector(
        scale.x * min(1, (pitch_x - .05) / (2 * x)),
        scale.y * min(1, (pitch_y - .05) / (2 * y)), scale.z))
tile_bounds = [a.get_actor_bounds(False) for a in tiles]

def overlaps(a, ae, b, be):
    return all(min(v + r, w + s) - max(v - r, w - s) > .05
               for v, r, w, s in ((a.x, ae.x, b.x, be.x), (a.y, ae.y, b.y, be.y)))

for i, (p, e) in enumerate(tile_bounds):
    assert not any(overlaps(p, e, q, f) for q, f in tile_bounds[:i])

# At crossing slabs, recess the structural underside above the finished face.
# Preserve the upper face and XY footprint so the recess cannot open an exterior seam.
finished = list(tile_bounds)
recessed = 0
for actor, p, e in sorted(ceilings, key=lambda item: (-item[2].x * item[2].y, item[0].get_actor_label())):
    bottom = p.z - e.z
    while any(abs(bottom - (q.z - f.z)) < 2.5 and overlaps(p, e, q, f) for q, f in finished):
        bottom += 3
    lift = min(bottom - (p.z - e.z), e.z)
    if lift:
        scale = actor.get_actor_scale3d()
        scale.z *= 1 - lift / (2 * e.z)
        actor.set_actor_scale3d(scale)
        location = actor.get_actor_location()
        location.z += lift / 2
        actor.set_actor_location(location, False, True)
        recessed += 1
    finished.append(actor.get_actor_bounds(False))

def mount(point, yaw, half_width, half_height, max_travel, stand_off, max_depth=120):
    along_x = abs(cos(radians(yaw))) > .5
    sign = 1 if (cos(radians(yaw)) if along_x else sin(radians(yaw))) > 0 else -1
    depth, lateral = ('x', 'y') if along_x else ('y', 'x')
    choices = []
    for p, e in walls:
        if getattr(e, depth) > 55 or getattr(e, lateral) < half_width + 3:
            continue
        edge = getattr(p, depth) + sign * getattr(e, depth)
        distance = sign * (getattr(point, depth) - edge)
        offset = getattr(point, lateral) - getattr(p, lateral)
        available = getattr(e, lateral) - half_width - 3
        correction = offset - max(-available, min(available, offset))
        if not -20 <= distance <= max_depth or abs(correction) > max_travel:
            continue
        if abs(point.z - p.z) + half_height + 2 > e.z:
            continue
        target = unreal.Vector(point.x, point.y, point.z)
        setattr(target, depth, edge + sign * stand_off)
        setattr(target, lateral, getattr(point, lateral) - correction)
        choices.append((abs(distance) + abs(correction), target))
    return min(choices, key=lambda row: row[0])[1] if choices else None

mounted = removed = 0
for actor in scene:
    if not isinstance(actor, unreal.DirectionalPanelActor):
        continue
    compact = str(actor.get_folder_path()) == 'Orion corridor directional panels'
    point = actor.get_actor_location()
    point.z += 36 if abs(actor.get_actor_scale3d().x - .40) < .001 else 0
    yaw = actor.get_actor_rotation().yaw
    scale = .24 if compact else .32
    # Terminal housing is on the +X side of its origin, while the display faces -X.
    target = mount(point, yaw + 180, 165 * scale, 96 * scale, 400, 49 * scale)
    if target is None:
        for turn in (0, 180, 90, -90):
            facing = yaw + turn
            target = mount(point, facing + 180, 165 * scale, 96 * scale,
                           650, 49 * scale, 475)
            if target is not None:
                actor.set_actor_rotation(unreal.Rotator(yaw=facing), True)
                if compact and turn:
                    heading = facing % 360
                    directions = {
                        90: "← AFT     /     FORWARD →",
                        270: "← FORWARD     /     AFT →",
                        0: "← STARBOARD     /     PORT →",
                        180: "← PORT     /     STARBOARD →",
                    }
                    page, _ = actor.get_editor_property("wayfinding_pages")
                    actor.set_editor_property("wayfinding_pages", [
                        page, unreal.Text(directions[(round(heading / 90) * 90) % 360])])
                break
    if target is None:
        unreal.log(f'ORION_UNSUPPORTED_WAYFINDING {actor.get_actor_label()}')
        assert actors.destroy_actor(actor)
        removed += 1
        continue
    actor.set_actor_scale3d(unreal.Vector(scale, scale, scale))
    actor.set_actor_location(target, False, True)
    actor.set_actor_enable_collision(False)
    mounted += 1

for actor in square['square wayfinding housing']:
    center, _ = actor.get_actor_bounds(False)
    yaw = actor.get_actor_rotation().yaw - 90
    target = mount(center, yaw, 40, 40, 25, 6.5)
    linked = [other for kind in ('square wayfinding display', 'square wayfinding text')
              for other in square[kind]
              if (other.get_actor_location() - center).length() < 45]
    # Small position indicators are already purely decorative. Keep them at their
    # authored landmarks if the nearby wall is outside the wall-mount search.
    for part in [actor, *linked]:
        part.set_actor_enable_collision(False)
        if target is not None:
            part.set_actor_location(part.get_actor_location() + target - center, False, True)
    mounted += target is not None

assert mounted > 0
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_CEILINGS_WAYFINDING tiles={len(tiles)} slab_recesses={recessed} wall_mounts={mounted} unsupported_removed={removed}')
