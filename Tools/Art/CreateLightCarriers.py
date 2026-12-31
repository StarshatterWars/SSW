"""Generate editable Blueprint children. The C++ parent owns all deck gear."""
import unreal as ue

assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)
tools = ue.AssetToolsHelpers.get_asset_tools()
for design, native, hull in (
    ("Mentor", "MentorCarrierActor", "Mentor"),
    ("AvengerCVL", "AvengerCarrierActor", "Mentor"),
    ("Varkesh", "VarkeshCarrierActor", "Varkesh"),
    ("VarkeshFCL", "VarkeshCarrierActor", "Varkesh"),
):
    path = "/Game/Models/" + design
    name = "BP_" + design
    target = path + "/" + name
    parent = ue.load_class(None, "/Script/StarshatterWars." + native)
    assert parent, native
    if assets.does_asset_exist(target):
        bp = assets.load_asset(target)
    else:
        factory = ue.BlueprintFactory()
        factory.set_editor_property("parent_class", parent)
        bp = tools.create_asset(name, path, ue.Blueprint, factory)
    assert bp, target
    ue.BlueprintEditorLibrary.compile_blueprint(bp)
    cls = bp.generated_class()
    assert cls and cls.get_path_name() == target + "." + name + "_C"
    actor = ue.get_default_object(cls)
    assert isinstance(actor, getattr(ue, native)), native
    expected = ue.load_asset(f"/Game/Models/{hull}/SM_{hull}")
    parts = actor.get_components_by_class(ue.StaticMeshComponent)
    assert expected and any(c.get_editor_property("static_mesh") == expected for c in parts), target
    assert assets.save_loaded_asset(bp, False)
    ue.log(f"CVL_OK {target} inherits {native}, mounted {hull}, {len(parts)} mesh components")
