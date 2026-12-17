"""Build a shallow perimeter weld strip from the indexed floor-to-shell survey."""
from pathlib import Path
import bpy,json,bmesh
root=Path(__file__).resolve().parents[1]
tris=json.loads((root/'Saved/Automation/OrionSeamFaces.json').read_text())
bpy.ops.wm.read_factory_settings(use_empty=True)
indices={}
faces=[tuple(indices.setdefault(tuple(v),len(indices)) for v in tri) for tri in tris]
name='SM_OrionDeckEdgeWelds'
mesh=bpy.data.meshes.new(name)
mesh.from_pydata([(x/100,y/100,z/100) for x,y,z in indices],[],faces)
bm=bmesh.new()
bm.from_mesh(mesh)
new=bmesh.ops.extrude_face_region(bm,geom=list(bm.faces))
bmesh.ops.translate(bm,vec=(0,0,-.025),verts=[v for v in new['geom'] if isinstance(v,bmesh.types.BMVert)])
bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
bm.to_mesh(mesh)
bm.free()
mesh.update()
obj=bpy.data.objects.new(name,mesh)
bpy.context.collection.objects.link(obj)
print('OBS welds',len(faces),obj.dimensions[:])
bpy.ops.export_scene.fbx(filepath=str(root/'ArtSource/Assets/Orion/Decks'/(name+'.fbx')),axis_forward='-Y',axis_up='Z',apply_unit_scale=True,mesh_smooth_type='FACE',add_leaf_bones=False)
