"""Project the CV6 patch onto the two uninterrupted armor panels below the bridge."""
import unreal as u
a=u.get_editor_subsystem(u.EditorAssetSubsystem)
e=u.MaterialEditingLibrary
folder='/Game/Models/Orion/Windows'
name='M_OrionSeal'
# The wardrobe patch can stream down to 32 px. Give the 27 m hull decal its own mip chain.
url=folder+'/T_OrionHullSeal'
tex=a.load_asset(url) if a.does_asset_exist(url) else a.duplicate_asset('/Game/OrionWardrobe/Insignia/T_CV6_Orion_Patch',url)
tex.set_editor_properties(dict(never_stream=True,max_texture_size=1024))
assert a.save_loaded_asset(tex,False)
mat=a.load_asset(folder+'/'+name) if a.does_asset_exist(folder+'/'+name) else u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder,u.Material,u.MaterialFactoryNew())
e.delete_all_material_expressions(mat)
mat.set_editor_properties(dict(blend_mode=u.BlendMode.BLEND_TRANSLUCENT,material_domain=u.MaterialDomain.MD_DEFERRED_DECAL))
n=e.create_material_expression(mat,u.MaterialExpressionTextureSample,-400,0)
n.set_editor_property('texture',tex)
assert e.connect_material_property(n,'RGB',u.MaterialProperty.MP_BASE_COLOR)
assert e.connect_material_property(n,'A',u.MaterialProperty.MP_OPACITY)
tone=e.create_material_expression(mat,u.MaterialExpressionMultiply,-160,190)
tone.set_editor_property('const_b',.22)
assert e.connect_material_expressions(n,'RGB',tone,'A')
assert e.connect_material_property(tone,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
e.recompile_material(mat)
assert a.save_loaded_asset(mat,False)
layout=a.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
marks=[m for m in layout.get_editor_property('decals') if m.get_editor_property('material')!=mat]
for side in (-1,1):
    item=u.OrionLaunchDecal()
    item.set_editor_properties(dict(material=mat,size=u.Vector(40,1350,1350),transform=u.Transform(location=u.Vector(5500,20865*side,1500),rotation=u.Rotator(yaw=-90*side,pitch=-22.02,roll=90))))
    marks.append(item)
layout.set_editor_property('decals',marks)
assert a.save_loaded_asset(layout,False)
u.log('SealPair saved')
