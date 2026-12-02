"""Shared corridor finish selection for review and live Orion."""
import re

import unreal

CEILING = '/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal'
MATTE = '/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel'
WALL_LABEL = re.compile(
    r'(?:corridor|passage|hallway|catwalk|stair|concourse|crossover|aisle|connector|circulation|shaft)'
    r'.*?(?:wall|bulkhead|closure|enclosure|cladding|partition|jamb|end cap|facing|collider)'
    r'|hall-to-room wall|hall inboard collider|hall end cap|orion wall detail'
    r'|orion room-side panel|inboard wall end cladding|existing upper room doorway return'
    r'|central rooms rear wall|outboard backing|core deck 3 (?:east|west) shaft guard'
    r'|inboard rooms dividing wall|plain aft bulkhead|room partition|doorway head'
    r'|rec stair .*?(?:wall|bulkhead|shaft return|stair skirt)'
    r'|crew passage side|stairs? surround|corridor lining'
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

def apply_wall(actor, matte):
    if not isinstance(actor, unreal.StaticMeshActor):
        return 0
    label = actor.get_actor_label()
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh = component.get_editor_property("static_mesh")
    model = mesh.get_name() if mesh else ""
    wall_model = re.search(r'corridor.*wall|interwall|interior.?wall|wall.?panel|wall.?lining',
                           model, re.IGNORECASE)
    if KEEP_LABEL.search(label) or not (WALL_LABEL.search(label) or wall_model):
        return 0
    return apply_opaque_slots(component, matte, label)


def apply_opaque_slots(component, finish, label):
    matched = 0
    for index in range(component.get_num_materials()):
        current = component.get_material(index)
        if current and re.search(r'glass|glazing|lens|emissive',current.get_name(),re.IGNORECASE):
            continue
        if current != finish:
            component.set_material(index, finish)
        assert component.get_material(index) == finish, label
        matched += 1

    return matched


CREW_FOLDER = re.compile(
    r'^Orion (?:accommodations?|enlisted berthing|officer|recreation|central core|Deck [5-9]\b|'
    r'Deck 11 connector quarters|command staterooms)\b|^Officer apartment$', re.IGNORECASE)
CREW_AREA = re.compile(
    r'^(?:Ready room review / |Forward windows / )|'
    r'^Orion .*?(?:galley|medbay|crew services|pilot berths)', re.IGNORECASE)
STRUCTURAL_WALL = re.compile(
    r'\b(?:wall|bulkhead|partition|cladding|lining|jamb|lintel|header|privacy return|'
    r'shaft side|end closure)\b', re.IGNORECASE)
FINISH_EXCLUSIONS = re.compile(
    r'collision|collider|decal|handrail|wall monitor|wall art|poster|notice|portrait|'
    r'fixture|diffuser|emergency|warning|recovery|flight edge|workshop|'
    r'forward bridge|cargo|freight', re.IGNORECASE)


def apply_crew_finish(actor, matte, charcoal):
    """Match opaque crew-room shells to the passage finishes, including older imported panels."""
    if not isinstance(actor, unreal.StaticMeshActor):
        return (0, 0)
    label = actor.get_actor_label()
    folder = str(actor.get_folder_path())
    if not (CREW_FOLDER.search(folder) or CREW_AREA.search(label)) or FINISH_EXCLUSIONS.search(label):
        return (0, 0)
    component = actor.static_mesh_component
    mesh = component.static_mesh
    if not mesh:
        return (0, 0)
    model = mesh.get_name()
    if re.search(r'ceiling|\broof\b', label, re.IGNORECASE):
        if model in ('Cube', 'SM_BedroomCeiling-3-V02'):
            return (0, apply_opaque_slots(component, charcoal, label))
    if not KEEP_LABEL.search(label) and (STRUCTURAL_WALL.search(label) or model in (
            'SM_BedroomWallPanel', 'SM_Interior_Wall_A_Door_frame')):
        return (apply_opaque_slots(component, matte, label), 0)
    return (0, 0)
