"""Fit the Living Quarters bedroom furnishings into Orion's windowless cabins."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion officer bedrooms'
PACK = '/Game/SciFiOrionMarsLivingQuarters/Blueprints'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level(MAP)
pattern = ('Two-person bunk','Berth locker','Cabin table','Cabin head privacy wall',
           'Cabin toilet','Cabin shower','Cabin shower tray')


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


templates = {variant:furniture_from_blueprint(variant) for variant in ('B','C')}
scene = actors.get_all_level_actors()
cabins = []
for actor in scene:
    if not isinstance(actor,unreal.TextRenderActor):
        continue
    text = str(actor.get_component_by_class(unreal.TextRenderComponent).get_editor_property('text'))
    point = actor.get_actor_location()
    if text.startswith('OFFICERS QUARTERS '):
        cabins.append((text,'C',unreal.Vector(62230,point.y-200,point.z-265),False))
    elif text.startswith('OFFICER CABIN '):
        cabins.append((text,'B',unreal.Vector(point.x-163.5,-990,point.z-238),True))
assert len(cabins)==11,cabins

for actor in scene:
    if not isinstance(actor,unreal.StaticMeshActor):
        continue
    label = actor.get_actor_label()
    folder = str(actor.get_folder_path())
    if folder.startswith(FOLDER+'/'):
        assert actors.destroy_actor(actor)
    elif label.startswith(('Ready room review / Officer cabin 1 ','Ready room review / Officer cabin 2 ')):
        if not label.endswith(('entry wall','entry header')):
            assert actors.destroy_actor(actor)
    elif folder=='Orion accommodations' and label in pattern:
        center, _ = actor.get_actor_bounds(False)
        if -5110 < center.y < -2800:
            assert actors.destroy_actor(actor)

for name,variant,origin,compact in cabins:
    for label,mesh,transform,materials,collision in templates[variant]:
        point = transform.translation + origin
        actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,point,
            unreal.MathLibrary.quat_rotator(transform.rotation))
        actor.set_actor_label(f'{name} / {label}')
        actor.set_folder_path(unreal.Name(f'{FOLDER}/{name}'))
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

assert levels.save_current_level()
unreal.log(f'ORION_OFFICER_BEDROOMS_SAVED cabins={len(cabins)} windowless=true')
