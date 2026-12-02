"""Create editable corridor Blueprint templates and place their instances."""
import unreal

TAGS = {'Stripe':'OrionStripe', 'StripeRight':'OrionStripe', 'SignHousing':'OrionIndicatorHousing', 'SignText':'OrionIndicatorText',
        'DoorInfill':'OrionDoorInfill','DoubleDoorLeft':'OrionDoubleDoorExtension',
        'DoubleDoorRight':'OrionDoubleDoorExtension','WindowInfill':'OrionWindowInfill',
        'WindowGlass':'OrionWindowGlass','Picture':'OrionPicture'}
DESTINATION = '/Game/ThirdPerson/OrionWayfinding/Circulation'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
subobjects = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
library = unreal.SubobjectDataBlueprintFunctionLibrary


def instance(name, label, anchor, parts, show_indicator=True):
    path = f'{DESTINATION}/{name}'
    origin = unreal.Transform(location=anchor)
    blueprint = assets.load_asset(path) if assets.does_asset_exist(path) else None
    if not blueprint:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property('parent_class', unreal.OrionCorridorPanel)
        blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, DESTINATION, unreal.Blueprint, factory)
        assert blueprint
    handles = subobjects.k2_gather_subobject_data_for_blueprint(blueprint)
    existing = {}
    for handle in handles:
        template = library.get_object_for_blueprint(library.get_data(handle), blueprint)
        if isinstance(template, unreal.SceneComponent):
            existing[template.get_name().removesuffix('_GEN_VARIABLE')] = template
    added_components = any(name not in existing for name in parts)
    for component_name, owner in parts.items() if added_components else ():
        source = (owner.static_mesh_component if isinstance(owner, unreal.StaticMeshActor)
                  else owner.get_component_by_class(unreal.TextRenderComponent))
        cls = unreal.StaticMeshComponent if isinstance(source, unreal.StaticMeshComponent) else unreal.TextRenderComponent
        template = existing.get(component_name)
        if template is None:
            handle, reason = subobjects.add_new_subobject(unreal.AddNewSubobjectParams(
                parent_handle=handles[0], new_class=cls, blueprint_context=blueprint))
            assert library.is_valid(library.get_data(handle)), reason
            subobjects.rename_subobject(handle, unreal.Text(component_name))
            template = library.get_object_for_blueprint(library.get_data(handle), blueprint)
        transform = unreal.MathLibrary.make_relative_transform(source.get_world_transform(), origin)
        for key, value in (('relative_location', transform.translation),
                           ('relative_rotation', unreal.MathLibrary.quat_rotator(transform.rotation)),
                           ('relative_scale3d', transform.scale3d)):
            template.set_editor_property(key, value)
        if cls == unreal.StaticMeshComponent:
            template.set_static_mesh(source.static_mesh)
            for index in range(source.get_num_materials()):
                template.set_material(index, source.get_material(index))
            template.set_collision_profile_name(source.get_collision_profile_name())
        else:
            for key in ('text', 'text_render_color', 'world_size', 'horizontal_alignment', 'vertical_alignment'):
                template.set_editor_property(key, source.get_editor_property(key))
    if not unreal.MathLibrary.class_is_child_of(blueprint.generated_class(), unreal.OrionCorridorPanel):
        unreal.BlueprintEditorLibrary.reparent_blueprint(blueprint, unreal.OrionCorridorPanel)
    defaults = unreal.get_default_object(blueprint.generated_class())
    if added_components or ('Stripe' in parts and not defaults.get_editor_property('stripe_material')):
        for handle in subobjects.k2_gather_subobject_data_for_blueprint(blueprint):
            template = library.get_object_for_blueprint(library.get_data(handle), blueprint)
            if isinstance(template, unreal.SceneComponent) and template.get_name().removesuffix('_GEN_VARIABLE') in TAGS:
                template.set_editor_property('component_tags', [
                    unreal.Name(TAGS[template.get_name().removesuffix('_GEN_VARIABLE')])])
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        defaults = unreal.get_default_object(blueprint.generated_class())
        configure(defaults, parts, show_indicator)
        assert assets.save_loaded_asset(blueprint, False)

    result = actors.spawn_actor_from_class(blueprint.generated_class(), anchor)
    assert result
    result.set_actor_label(label)
    result.set_folder_path(next(iter(parts.values())).get_folder_path())
    configure(result, parts, show_indicator)
    for owner in parts.values():
        assert actors.destroy_actor(owner)
    return result


def configure(actor, parts, show_indicator):
    if 'Stripe' not in parts:
        return
    actor.set_editor_property('stripe_material', parts['Stripe'].static_mesh_component.get_material(0))
    actor.set_editor_property('show_deck_indicator', show_indicator)
    if 'SignText' in parts:
        label = parts['SignText'].get_component_by_class(unreal.TextRenderComponent)
        actor.set_editor_property('deck_indicator_text', label.get_editor_property('text'))
