"""Blender 4.1. Unit decal for Proxima's tapered concrete tower footing."""
from pathlib import Path
import bpy
from math import hypot

bpy.ops.wm.read_factory_settings(use_empty=True)
name = 'SM_JanekAllianceMark'
mesh = bpy.data.meshes.new(name)
# FBX import reverses Y. Face the south apron (-Y in UE), top towards the shaft.
y, z = 2.4, 9.69
d = 2 * hypot(y, z)
mesh.from_pydata([(-.5,y/d,-z/d),(-.5,-y/d,z/d),(.5,-y/d,z/d),(.5,y/d,-z/d)],
                 [], [(0,1,2,3)])
uv = mesh.uv_layers.new(name='UVMap')
for loop, point in zip(uv.data, [(0,0),(0,1),(1,1),(1,0)]):
    loop.uv = point
mesh.update()
obj = bpy.data.objects.new(name, mesh)
bpy.context.collection.objects.link(obj)
bpy.ops.export_scene.fbx(filepath=str(Path(__file__).with_name(name+'.fbx')),
    object_types={'MESH'}, axis_forward='-Y', axis_up='Z', bake_anim=False)
