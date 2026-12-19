"""Bake importer interaction sequences to Orion pilot arms with the existing Manny rig."""
import unreal as u

def retarget():
    source = u.load_asset('/Game/Characters/Mannequins/Meshes/SKM_Manny')
    pilot = u.load_asset('/Game/OrionWardrobe/Assembled/MH_OrionPilot/Body/SKM_MH_OrionPilot_BodyMesh')
    folder = '/Game/OrionWardrobe/Animation'
    rig = u.load_asset(folder + '/RTG_OrionMannyToPilot')
    assert source and pilot and rig
    clips = ['Toggle_Swith/AS_Toggle_Switch_on', 'Toggle_Swith/AS_Toggle_Switch_off',
             'keypad/AS_Keypad_Clicks', 'Knob/AS_Knob_Rotate']
    args = u.IKRetargetBatchOperationInputs()
    data = [u.EditorAssetLibrary.find_asset_data('/Game/Intrection_Pack/Animations/'+s) for s in clips]
    assert all(isinstance(item.get_asset(), u.AnimSequence) for item in data)
    for k,v in dict(assets_to_retarget=data, source_mesh=source, target_mesh=pilot, ik_retarget_asset=rig,
                    search='AS_', replace='MH_Orion_', target_path=folder, include_referenced_assets=False,
                    overwrite_existing_files=True).items():
        args.set_editor_property(k,v)
    result = u.IKRetargetBatchOperation.run_batch_retarget(args)
    assert len(result)==len(clips), result
    for item in result:
        clip = item.get_asset()
        assert clip.get_editor_property('skeleton')==pilot.get_editor_property('skeleton')
        assert clip.get_play_length()>0 and u.EditorAssetLibrary.save_loaded_asset(clip)
        u.log('INTERACT_OK %s %.3f' % (clip.get_path_name(),clip.get_play_length()))

retarget()
