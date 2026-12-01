"""Set explicit Top and Bottom inputs on imported Orion material blends."""
import unreal
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
for name in ('Grime','Grunge'):
    path='/Game/OrionMarsOperations/Materials/Material_layers_Blend/MLB_MatLayer_'+name
    function=assets.load_asset(path)
    assert function
    nodes={str(o.get_editor_property('input_name')):o
           for o in unreal.ObjectIterator(unreal.MaterialExpressionFunctionInput)
           if o.get_path_name().startswith(function.get_path_name()+':')}
    for label,relevance in (('Top Layer1',unreal.BlendInputRelevance.TOP),
                            ('Bottom Layer1',unreal.BlendInputRelevance.BOTTOM)):
        node=nodes[label]
        node.set_editor_property('blend_input_relevance',relevance)
        assert node.get_editor_property('blend_input_relevance')==relevance
    unreal.MaterialEditingLibrary.update_material_function(function)
    assert assets.save_loaded_asset(function,False)
unreal.log('ORION_LEGACY_BLEND_INPUTS_FIXED')
