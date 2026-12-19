"""Regenerate the carrier slabs with an opening inside Main Engineering."""
from pathlib import Path
import bpy
from mathutils import Vector
root=Path(__file__).resolve().parents[1]/'ArtSource/Assets/Orion/Decks'
for name in ('Orion_D10_Floor_EngineeringSpine','SM_OrionDeck11Welded','SM_OrionD12HullExtension','SM_OrionD13HullExtension'):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(root/(name+'.fbx')))
    obj,=bpy.context.scene.objects
    def hit(x,y):
        return obj.ray_cast(obj.matrix_world.inverted()@Vector((x,y,100)),Vector((0,0,-1)))[0]
    probes=[(x,y) for x in range(-945,-820) for y in range(-32,33)]
    outside=[(x,y) for x in (-946,-819,-810,0) for y in (-34,-20,0,20,34)]
    expected=[hit(*p) for p in outside]
    count=sum(hit(*p) for p in probes)
    print(name,count,expected,flush=True)
    if not count: continue
    # Place each cut inside the enclosing bulkhead, leaving no exposed gap.
    bpy.ops.mesh.primitive_cube_add(location=(-883,0,0))
    tool=bpy.context.object
    tool.data.uv_layers.remove(tool.data.uv_layers.active)
    tool.dimensions=(125.8,65.82,50)
    bpy.context.view_layer.update()
    mod=obj.modifiers.new('Engineering aperture','BOOLEAN')
    mod.operation='DIFFERENCE'
    mod.object=tool
    mod.solver='EXACT'
    bpy.context.view_layer.objects.active=obj
    bpy.ops.object.modifier_apply(modifier=mod.name)
    bpy.data.objects.remove(tool,do_unlink=True)
    bpy.context.view_layer.update()
    assert [hit(*p) for p in outside]==expected
    assert not any(hit(*p) for p in probes)
    while len(obj.data.uv_layers)>1: obj.data.uv_layers.remove(obj.data.uv_layers[-1])
    assert len(obj.data.uv_layers)==1 and len(obj.data.materials)==3
    for f in obj.data.polygons:
        if abs(f.normal.z)<.01 and -946<f.center.x<-820 and abs(f.center.y)<33:
            f.material_index=2
    obj.name=name+'_MainEngineering'
    bpy.ops.export_scene.fbx(filepath=str(root/(obj.name+'.fbx')),axis_forward='-Y',axis_up='Z',apply_unit_scale=True,mesh_smooth_type='FACE',add_leaf_bones=False)
