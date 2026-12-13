"""Create the standalone Unreal Editor map for the Orion readying room."""

import unreal


MAP = "/Game/ThirdPerson/Maps/OrionWalkability"
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)

if assets.does_asset_exist(MAP):
    raise RuntimeError(f"{MAP} already exists. The test map may contain hand-authored changes.")
if not levels.new_level(MAP):
    raise RuntimeError(f"Could not create {MAP}")

orion_class = unreal.load_class(None, "/Script/StarshatterWars.OrionShipActor")
orion = actors.spawn_actor_from_class(orion_class, unreal.Vector())
orion.set_actor_label("Orion - 2.23 km")
orion.set_actor_scale3d(orion.get_actor_scale3d() * 100.0)
for positive_lane in (False, True):
    orion.set_fighter_elevator_height(positive_lane, 1.0)
    orion.set_bulkhead_door_opening(positive_lane, 0.0)

pieces = {part.get_name(): part for part in orion.get_components_by_class(unreal.StaticMeshComponent)}
deck = pieces["ReadyingCenterDeck"]
center, extent, _ = unreal.SystemLibrary.get_component_bounds(deck)
facing = deck.get_right_vector().rotator()
start = actors.spawn_actor_from_class(
    unreal.PlayerStart,
    unreal.Vector(center.x, center.y, center.z + extent.z + 110.0),
    unreal.Rotator(yaw=facing.yaw),
)
start.set_actor_label("Manny - center walkway")

for name in ("ReadyingCenterDeck", "ReadyingRearDeck", "ReadyingThresholdDeck"):
    floor = pieces[name].get_world_location()
    light = actors.spawn_actor_from_class(
        unreal.PointLight, unreal.Vector(floor.x, floor.y, floor.z + 1800.0)
    )
    light.set_actor_label(f"Work light - {name}")
    component = light.get_component_by_class(unreal.PointLightComponent)
    component.set_mobility(unreal.ComponentMobility.MOVABLE)
    component.set_intensity(18000.0)
    component.set_attenuation_radius(6500.0)
    component.set_cast_shadows(False)

if not levels.save_current_level():
    raise RuntimeError(f"Could not save {MAP}")
unreal.log(f"ORION_WALKABILITY_MAP_SAVED {MAP}")
