"""Place one compact direction display in each fitted Orion corridor section."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion corridor directional panels'
DECKS = (
    (-5500, '14'), (-2034, '13'), (-654, '12'), (-234, '11'), (186, '10'),
    (605, '10A'), (1024, '10B'), (1443, '10C'), (1830, '9'), (2318, '9A'),
    (2825, '8'), (3800, '7'), (5100, '6'), (7200, '5'), (10900, '4'),
    (14410, '3'), (16560, '2'), (17360, '1'),
)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level(MAP)
scene = actors.get_all_level_actors()
import re

assigned = {}
used_ids = set()
existing = []
mount_height = 218.
panel_scale = unreal.Vector(.40,.40,.40)
walls = []
for actor in scene:
    if not isinstance(actor,unreal.StaticMeshActor):
        continue
    label = actor.get_actor_label().lower()
    if not re.search(r'wall|bulkhead|partition|cladding|enclosure',label) or re.search(
            r'glass|window|door|ceiling|floor|collider|hidden',label):
        continue
    center,extent = actor.get_actor_bounds(False)
    if extent.z >= 40 and min(extent.x,extent.y) <= 45:
        walls.append((center,extent))
junctions = sorted((panel for panel in scene if isinstance(panel, unreal.DirectionalPanelActor)),
                   key=lambda panel: panel.get_actor_label())

# Reserve old addresses even if a route has moved since the last build.
for panel in junctions:
    identifier = str(panel.get_editor_property('panel_id'))
    if re.fullmatch(r'\d{2}-\d{2}',identifier):
        assert identifier not in used_ids, identifier
        used_ids.add(identifier)
        assigned[panel.get_actor_label().rsplit(' / ',1)[-1]] = identifier

def next_id(deck):
    for number in range(1,100):
        identifier = f'{deck:02d}-{number:02d}'
        if identifier not in used_ids:
            used_ids.add(identifier)
            return identifier
    raise ValueError(f'Deck {deck} has more than 99 panel addresses')

for actor in junctions:
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)
        continue
    point = actor.get_actor_location()
    elevation,_ = min(DECKS,key=lambda entry: abs(point.z-243.-entry[0]))
    point.z = elevation + mount_height
    actor.set_actor_location(point,False,True)
    actor.set_actor_scale3d(panel_scale)
    existing.append(point)
    label = actor.get_actor_label()
    match = re.match(r'DECK (\d{1,2})',label)
    assert match,label
    panel_id = assigned.get(label.rsplit(' / ',1)[-1]) or next_id(int(match.group(1)))
    actor.set_editor_property('panel_id',unreal.Name(panel_id))

sections = [actor for actor in scene if isinstance(actor, unreal.OrionCorridorSectionActor)]
sections.sort(key=lambda actor: str(actor.get_editor_property('section').get_editor_property('section_id')))
placed = []
for corridor in sections:
    section = corridor.get_editor_property('section')
    identifier = str(section.get_editor_property('section_id'))
    half_length = section.get_editor_property('length') * .5
    half_width = section.get_editor_property('width') * .5
    frame = corridor.get_actor_transform()
    center = corridor.get_actor_location()
    yaw = corridor.get_actor_rotation().yaw
    elevation, deck = min(DECKS, key=lambda row: abs(center.z-row[0]))
    side = 'STARBOARD' if center.y > 800 else 'PORT' if center.y < -800 else 'CENTRAL'
    location = f'DECK {deck} / {side}' if abs(elevation-center.z) < 200 else f'ORION / {side} PASSAGE'

    # Prefer a continuous backing wall and keep the same mounting height.
    candidates = []
    for longitudinal,wall in ((-.30,1),(.30,1),(0,1),(-.30,-1),(.30,-1),(0,-1),(-.65,1),(.65,-1)):
        point = frame.transform_location(unreal.Vector(
            half_length*longitudinal, (half_width-20)*wall, mount_height))
        if any((point.x-other.x)**2+(point.y-other.y)**2 < 175**2
               and abs(point.z-other.z)<75 for other in existing+placed):
            continue
        backing = frame.transform_location(unreal.Vector(
            half_length*longitudinal, (half_width+4)*wall,mount_height))
        has_wall = any(abs(backing.z-c.z)+32 < e.z
                       and abs(backing.x-c.x)+(55 if abs(yaw)<45 else -35)<e.x
                       and abs(backing.y-c.y)+(-35 if abs(yaw)<45 else 55)<e.y
                       for c,e in walls)
        candidates.append((has_wall,point,wall))
    placed_panel = bool(candidates)
    if placed_panel:
        _,point,wall = next((c for c in candidates if c[0]),candidates[0])
    assert placed_panel, identifier

    # The panel faces the corridor. The directions are from the viewer's side
    # of the display, while port/starboard and forward/aft remain ship-relative.
    if abs(yaw) < 45:
        directions = '← AFT     /     FORWARD →' if wall > 0 else '← FORWARD     /     AFT →'
    else:
        directions = '← STARBOARD     /     PORT →' if wall > 0 else '← PORT     /     STARBOARD →'
    facing = yaw + (90 if wall>0 else -90)
    panel = actors.spawn_actor_from_class(unreal.DirectionalPanelActor,point,unreal.Rotator(yaw=facing))
    assert panel, identifier
    panel.set_actor_label(f'{location} / {identifier}')
    panel.set_folder_path(unreal.Name(FOLDER))
    panel.set_actor_scale3d(panel_scale)
    address = assigned.get(identifier) or next_id(int(deck.rstrip('ABC')))
    panel.set_editor_property('panel_id',unreal.Name(address))
    panel.set_editor_property('wayfinding_pages',[unreal.Text(location),unreal.Text(directions)])
    placed.append(point)

assert len(placed)==len(sections)>0
assert levels.save_current_level()
unreal.log(f'ORION_CORRIDOR_DIRECTIONAL_PANELS covered={len(placed)} junctions={len(existing)}')
