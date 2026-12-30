"""Build the storm voice in UE with -run=pythonscript. No external audio is fetched."""
import unreal as u

FOLDER = '/Game/Hyper/ResourcePack/Sounds/Weather'
NAME = 'MS_SSW_Thunder'
wave = u.load_asset(FOLDER + '/Thunder')
assert isinstance(wave, u.SoundWave)
u.log('SSW Thunder wave: ' + wave.get_path_name())
sub = u.get_engine_subsystem(u.MetaSoundBuilderSubsystem)
editor = u.get_editor_subsystem(u.MetaSoundEditorSubsystem)


def checked(result):
    if isinstance(result, tuple):
        *values, status = result
    else:
        values, status = [], result
    if status != u.MetaSoundBuilderResult.SUCCEEDED:
        raise RuntimeError(str(status))
    return values[0] if len(values) == 1 else values


def make_graph():
    builder, start, end, outputs = checked(sub.create_source_builder(NAME + '_Builder'))
    node = checked(builder.add_node_by_class_name(u.MetasoundFrontendClassName(namespace='UE', name='Wave Player', variant='Mono')))

    def input_pin(key):
        return checked(builder.find_node_input_by_name(node, key))

    def output_pin(key):
        return checked(builder.find_node_output_by_name(node, key))

    checked(builder.set_node_input_default(input_pin('Wave Asset'), sub.create_object_meta_sound_literal(wave)))
    semitones, port_type = sub.create_float_meta_sound_literal(0.0)
    pitch = checked(builder.add_graph_input_node('ThunderPitch', port_type, semitones))
    checked(builder.connect_nodes(pitch, input_pin('Pitch Shift')))
    checked(builder.connect_nodes(start, input_pin('Play')))
    checked(builder.connect_nodes(output_pin('Out Mono'), outputs[0]))
    checked(builder.connect_nodes(output_pin('On Finished'), end))
    return checked(editor.build_to_asset(builder, 'Fractal Dev Games', NAME, FOLDER))


if not u.EditorAssetLibrary.does_asset_exist(FOLDER + '/' + NAME):
    sound = make_graph()
    assert u.EditorAssetLibrary.save_loaded_asset(sound, False)
assert isinstance(u.load_asset(FOLDER + '/' + NAME), u.MetaSoundSource)
u.log('SSW Thunder graph saved')
