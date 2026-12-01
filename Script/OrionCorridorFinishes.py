"""Shared corridor finish selection for review and live Orion."""
import re

import unreal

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
    matched = 0
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh = component.get_editor_property("static_mesh")
    model = mesh.get_name() if mesh else ""
    wall_model = re.search(r'corridor.*wall|interwall|interior.?wall|wall.?panel|wall.?lining',
                           model, re.IGNORECASE)
    if KEEP_LABEL.search(label) or not (WALL_LABEL.search(label) or wall_model):
        return 0
    for index in range(component.get_num_materials()):
        current = component.get_material(index)
        if current and re.search(r'glass|glazing|lens|emissive',current.get_name(),re.IGNORECASE):
            continue
        if current != matte:
            component.set_material(index, matte)
        assert component.get_material(index) == matte, label
        matched += 1

    return matched
