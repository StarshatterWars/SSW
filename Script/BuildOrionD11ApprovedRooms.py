"""Build the approved Deck 11 room shells around the existing crossover routes."""
from pathlib import Path
import json
import sys

import unreal

root = Path(unreal.Paths.project_dir())
sys.path.insert(0, str(root / 'Script'))
from ExportOrionLaunchLayout import export_layout

actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
folder = 'Orion Deck 11 approved room shells'
floor = -234.1747139
cube = unreal.load_asset('/Engine/BasicShapes/Cube')
matte = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
leaf = unreal.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_')
assert all((cube, matte, leaf))
data = json.loads((root / 'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionD11ApprovedRooms.json').read_text())

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()

def bounds(actor):
    center, extent = actor.get_actor_bounds(False)
    return [center.x-extent.x, center.x+extent.x, center.y-extent.y, center.y+extent.y,
            center.z-extent.z, center.z+extent.z]

def spawn(cls, label, position, yaw=0):
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(*position), unreal.Rotator(yaw=yaw))
    assert actor, label
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    return actor

def block(label, box, material=matte, collision='BlockAll'):
    dimensions = [box[i+1]-box[i] for i in (0, 2, 4)]
    assert min(dimensions) > .01, (label, box)
    a = spawn(unreal.StaticMeshActor, label, [(box[i]+box[i+1])/2 for i in (0, 2, 4)])
    a.set_actor_scale3d(unreal.Vector(*(size/100 for size in dimensions)))
    component = a.static_mesh_component
    component.set_static_mesh(cube)
    component.set_material(0, material)
    component.set_collision_profile_name(collision)

def find_box(candidates, doorway, axis, half):
    fixed = 2-axis
    return [(a,b) for a,b in candidates if b[axis] < doorway[axis//2]-half
            and b[axis+1] > doorway[axis//2]+half
            and abs((b[fixed]+b[fixed+1])/2-doorway[fixed//2]) < 80
            and b[fixed+1]-b[fixed] < 30]

assert not any(str(a.get_folder_path()) == folder for a in scene), 'Room shells already installed'
wall_names = {'Connector wall', 'D11-F07 transverse wall', 'D11-F08 transverse wall', 'Deck 11 matte wall'}
stripe_names = {'Deck 11 continuous stripe', 'Deck 11 wall stripe splice'}
walls = [(a,bounds(a)) for a in scene if isinstance(a, unreal.StaticMeshActor)
         and a.get_actor_label() in wall_names and not a.is_hidden_ed()]
stripes = [(a,bounds(a)) for a in scene if isinstance(a, unreal.StaticMeshActor)
           and a.get_actor_label() in stripe_names and not a.is_hidden_ed()]

prepared = []
wall_cuts = set()
for room in data:
    frame = room['frame']
    outline = [v*100 for v in room['bounds_m']]
    doorway = [v*100 for v in room['door_m']]
    side = -1 if room['side'] == 'port' else 1
    if frame == 7:
        # Keep the existing interior windows beside the entries.
        doorway[1] = side*1490
    if frame == 8:
        # The cross-frame side corridor takes priority on both sides.
        outline[3 if side == 1 else 2] = side*1784
    axis = 2 if frame else 0
    fixed = 2-axis
    match = [(a,b) for a,b in find_box(walls, doorway, axis, 88)
             if abs(b[4]-floor)<1 and b[5] > floor+300]
    assert len(match) == 1, (room, [(a.get_actor_label(),b) for a,b in match])
    entrance, wall = match[0]
    center = (wall[fixed]+wall[fixed+1])/2
    low_side = abs(outline[fixed]-doorway[fixed//2]) < abs(outline[fixed+1]-doorway[fixed//2])
    perimeter_edge = fixed if low_side else fixed+1
    outline[perimeter_edge] = wall[fixed+1 if low_side else fixed]
    cuts = [(entrance,wall)]
    if not frame:
        cuts += [(a,b) for a,b in find_box(stripes, doorway, axis, 88)
                 if floor+96 < b[4] < floor+103]
    for a,_ in cuts:
        assert a.get_path_name() not in wall_cuts, a
        wall_cuts.add(a.get_path_name())
    ident = f'D11-F{frame:02d}-{room["side"][0].upper()}'
    prepared.append((f'{ident} {room["name"]}', outline, doorway, axis, center, perimeter_edge, cuts))

def cut_entry(source, box, axis, coordinate):
    component = source.static_mesh_component
    pieces = [box.copy(), box.copy()]
    pieces[0][axis+1] = coordinate-87
    pieces[1][axis] = coordinate+87
    if box[5] > floor+210:
        header = box.copy()
        header[axis:axis+2] = [coordinate-87, coordinate+87]
        header[4] = floor+210
        pieces.append(header)
    for piece in pieces:
        block(source.get_actor_label()+' / room entry',piece,component.get_material(0),
              component.get_collision_profile_name())
    assert actors.destroy_actor(source)

for name, outline, doorway, axis, center, entrance_edge, cuts in prepared:
    for actor, box in cuts:
        cut_entry(actor, box, axis, doorway[axis//2])
    for edge in range(4):
        if edge == entrance_edge:
            continue
        piece = outline.copy()
        if edge % 2:
            piece[edge-1] = piece[edge]-16
        else:
            piece[edge+1] = piece[edge]+16
        # Shorten lateral pieces at the ends so only one wall owns each corner.
        if edge >= 2:
            piece[0] += 16 if entrance_edge != 0 else 0
            piece[1] -= 16 if entrance_edge != 1 else 0
        block(name+' / partition', piece+[floor, cuts[0][1][5]])

    doorway[(2-axis)//2] = center
    door = spawn(unreal.PersonnelSlidingDoor, name+' / sliding door', doorway+[floor+105],
                 yaw=90 if axis == 2 else 0)
    component = door.get_editor_property('leaf_mesh')
    extent, pivot = leaf.get_bounds().box_extent, leaf.get_bounds().origin
    scale = unreal.Vector(87/max(extent.x,1), 10/max(extent.y,1), 105/max(extent.z,1))
    component.set_static_mesh(leaf)
    component.set_relative_scale3d(scale)
    component.set_relative_location(unreal.Vector(-pivot.x*scale.x,-pivot.y*scale.y,-pivot.z*scale.z),False,True)

    fixed = 2-axis
    face = -1 if entrance_edge % 2 == 0 else 1
    caption = doorway.copy()
    caption[fixed//2] += face*12
    yaw = (0 if face > 0 else 180) if axis == 2 else face*90
    label = spawn(unreal.TextRenderActor, name+' / identifier', caption+[floor+243],yaw).text_render
    label.set_text(name.upper())
    label.set_world_size(10)
    label.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    label.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
    unreal.log(f'ORION_D11_ROOM_ENTRY {name} {doorway}')

assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_D11_ROOM_SHELLS_EXPORTED {len(prepared)}')
unreal.SystemLibrary.quit_editor()
