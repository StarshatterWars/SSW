"""Create the raised Serpentine lettering for the recessed bridge name band."""
import bpy,math
from pathlib import Path
root=Path('D:/SSW')
out=Path(__file__).resolve().parent
bpy.ops.wm.read_factory_settings(use_empty=True)
font=bpy.data.fonts.load(str(root/'Content/Font/SERPNTB.TTF'))
bpy.ops.object.text_add()
o=bpy.context.object
o.name='SM_OrionRegistry'
o.data.font=font
o.data.body='CV6   ORION'
o.data.align_x='CENTER'
o.data.align_y='CENTER'
o.data.space_character=1.25
o.data.resolution_u=8
o.data.extrude=.003
o.data.bevel_depth=.0015
o.data.bevel_resolution=1
bpy.ops.object.convert(target='MESH')
bpy.ops.object.origin_set(type='ORIGIN_GEOMETRY',center='BOUNDS')
o.location=(0,0,0)
o.dimensions=(33,3.45,.065)
bpy.context.view_layer.update()
o.rotation_euler.x=math.pi/2
bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
bpy.ops.export_scene.fbx(filepath=str(out/'SM_OrionRegistry.fbx'),use_selection=True,object_types={'MESH'},bake_anim=False,mesh_smooth_type='FACE')
print('Registry',list(o.dimensions))
