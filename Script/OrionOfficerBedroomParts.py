"""Shared Living Quarters furnishing template for the Orion officer cabins."""
import unreal

PACK = '/Game/SciFiOrionMarsLivingQuarters/Blueprints'
FOLDER = 'Orion officer bedrooms'
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)


def furniture_from_blueprint(variant):
    name = f'BP_BedroomOuter_{variant}'
    blueprint = unreal.load_class(None,f'{PACK}/{name}.{name}_C')
    assert blueprint, name
    source = actors.spawn_actor_from_class(blueprint,unreal.Vector(0,0,600000))
    assert source
    try:
        parts = []
        for component in source.get_components_by_class(unreal.StaticMeshComponent):
            mesh = component.get_editor_property('static_mesh')
            if not mesh:
                continue
            key = mesh.get_name().lower()
            if any(word in key for word in ('window','glass','floorbedroom','bedroomceiling','bedroomwall')):
                continue
            transform = unreal.MathLibrary.make_relative_transform(component.get_world_transform(),
                                                                    source.get_actor_transform())
            materials = tuple(component.get_material(i) for i in range(component.get_num_materials()))
            collision = component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION
            parts.append((component.get_name(),mesh,transform,materials,collision))
        assert len(parts) >= 20, name
        return parts
    finally:
        assert actors.destroy_actor(source)


def place_bedroom(name, parts, origin, compact=False, folder=FOLDER):
    for label,mesh,transform,materials,collision in parts:
        point = transform.translation + origin
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,point,
            unreal.MathLibrary.quat_rotator(transform.rotation))
        actor.set_actor_label(f'{name} / {label}')
        actor.set_folder_path(unreal.Name(f'{folder}/{name}'))
        actor.set_actor_scale3d(transform.scale3d)
        component = actor.get_component_by_class(unreal.StaticMeshComponent)
        component.set_static_mesh(mesh)
        for index,material in enumerate(materials):
            if material:
                component.set_material(index,material)
        component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
        center, extent = actor.get_actor_bounds(False)
        if compact:
            assert center.x-extent.x > origin.x-90 and center.x+extent.x < origin.x+420, label
        assert center.z+extent.z < origin.z+355, label
