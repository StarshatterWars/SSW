"""Build Duna's gas giant instance with the warm palette of Loris System/duna.jpg."""
import unreal as u

folder = "/Game/GameData/Galaxy/GasGiants/"
assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
edit = u.MaterialEditingLibrary
path = folder+"MI_duna"
instance = (assets.load_asset(path) if assets.does_asset_exist(path)
            else assets.duplicate_asset(folder+"MI_GasGiant1",path))
assert instance and instance.get_editor_property("parent").get_name()=="M_Gas_Planet_Master"
bands = {
    "Deep Clouds": ("744c37","946748","ac7956","c39170"),
    "Equator Clouds": ("a46949","c48b69","d19c79","dfb38d"),
    "Tropics Clouds": ("93674b","b28060","c69a76","d3ac8d"),
    "Poles": ("84644c","987761","b49172","c39b7c"),
}
def linear(v):
    v /= 255.
    return v/12.92 if v<=.04045 else ((v+.055)/1.055)**2.4
for band,colors in bands.items():
    for i,hexcode in enumerate(colors,1):
        key = f"{band} Color {i}"
        color = u.LinearColor(*(linear(v) for v in bytes.fromhex(hexcode)),1.)
        # UE 5.8's setter returns false even after a successful write.
        edit.set_material_instance_vector_parameter_value(instance,key,color)
        actual = edit.get_material_instance_vector_parameter_value(instance,key)
        assert all(abs(getattr(actual,c)-getattr(color,c))<1e-5 for c in "rgba"),key
edit.update_material_instance(instance)
assert assets.save_loaded_asset(instance,False)
u.log("DUNA_OK "+path)
