"""Install the edited core review in live Orion while preserving the flight spawn."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout
from OrionCorridorFinishes import CEILING, MATTE, apply_crew_finish, apply_wall

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
matte = assets.load_asset(MATTE)
charcoal = assets.load_asset(CEILING)
assert matte and charcoal

# The baked carrier renders these materials on instanced meshes.
for material in (matte, charcoal):
    if not material.get_editor_property("used_with_nanite"):
        material.set_editor_property("used_with_nanite", True)
        unreal.MaterialEditingLibrary.recompile_material(material)
        assert assets.save_loaded_asset(material)


# Point lights sit close to the deckhead in the mess and berthing corridors.
# Keep their diffuse light while preventing white specular hotspots on the paint.
edit = unreal.MaterialEditingLibrary
pin = unreal.MaterialProperty.MP_SPECULAR
specular = edit.get_material_property_input_node(charcoal, pin)
if specular is None or (isinstance(specular, unreal.MaterialExpressionConstant)
                        and specular.get_editor_property('r') != 0.0):
    if specular is None:
        specular = edit.create_material_expression(charcoal, unreal.MaterialExpressionConstant, -280, 250)
        assert edit.connect_material_property(specular, '', pin)
    specular.set_editor_property('r', 0.0)
    edit.recompile_material(charcoal)
    assert assets.save_loaded_asset(charcoal, False)


def finish_crew_areas(map_name):
    assert levels.load_level("/Game/ThirdPerson/Maps/" + map_name)
    walls = ceilings = 0
    for actor in actors.get_all_level_actors():
        wall_slots, ceiling_slots = apply_crew_finish(actor, matte, charcoal)
        walls += wall_slots
        ceilings += ceiling_slots
    assert walls > 0 and ceilings > 0, (map_name, walls, ceilings)
    unreal.log(f"ORION_CREW_FINISH map={map_name} wall_slots={walls} ceiling_slots={ceilings}")


finish_crew_areas("OrionOfficerApartment")
assert levels.save_current_level()

finish_crew_areas("OrionReadyRoomReview")
player_start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
                 if isinstance(actor, unreal.PlayerStart))
assert levels.save_current_level()

finish_crew_areas("OrionCentralCoreReview")
# The near-ceiling sources lit a small spot much more strongly than the mess floor.
crew_decks = (185.8252861, -234.1747139, -654.1747139)
mess_lights = housing_slots = 0
for actor in actors.get_all_level_actors():
    label = actor.get_actor_label()
    if isinstance(actor, unreal.PointLight) and label in ("Crew mess ceiling light", "Officers mess ceiling light"):
        point = actor.get_actor_location()
        deck = min(crew_decks, key=lambda z: abs(point.z - 342 - z))
        point.z = deck + 265
        actor.set_actor_location(point, False, True)
        actor.get_component_by_class(unreal.PointLightComponent).set_intensity(780)
        mess_lights += 1
    elif isinstance(actor, unreal.StaticMeshActor) and str(actor.get_folder_path()).startswith(
            ("Orion officer accommodation wings/Furnishings/", "Orion officer bedrooms/",
             "Orion officer allocation/", "Orion command staterooms/")):
        component = actor.static_mesh_component
        for index in range(component.get_num_materials()):
            material = component.get_material(index)
            if material and material.get_name() in ("MI_BedroomBedFrame", "MI_BedroomBedFrameShower", "MI_DeskV02_2_White"):
                component.set_material(index, matte)
                housing_slots += 1
unreal.log(f"ORION_CREW_GLARE mess_lights={mess_lights} housing_slots={housing_slots}")
slots = sum(apply_wall(actor, matte) for actor in actors.get_all_level_actors())
assert slots > 150, slots
assert levels.save_current_level()
unreal.log(f"ORION_LIVE_MATTE_WALLS slots={slots}")
export_layout(player_start)
