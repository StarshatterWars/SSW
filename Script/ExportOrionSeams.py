"""Build a shallow perimeter weld strip from the indexed floor-to-shell survey."""
from pathlib import Path
import bpy,json,bmesh
root=Path(__file__).resolve().parents[1]
import sys
deck=next((n for n in (12,13) if f'-D{n}' in sys.argv),0)
source=f'OrionD{deck}Faces' if deck else 'OrionSeamFaces'
tris=json.loads((root/f'Saved/Automation/{source}.json').read_text())
bpy.ops.wm.read_factory_settings(use_empty=True)
indices={}
faces=[tuple(indices.setdefault(tuple(v),len(indices)) for v in tri) for tri in tris]
name=f'SM_OrionD{deck}HullExtension' if deck else 'SM_OrionDeckEdgeWelds'
mesh=bpy.data.meshes.new(name)
# Undo the UE FBX importer Y reflection for surveyed ship-local coordinates.
mesh.from_pydata([(x/100,-y/100,z/100) for x,y,z in indices],[],faces)
bm=bmesh.new()
bm.from_mesh(mesh)
new=bmesh.ops.extrude_face_region(bm,geom=list(bm.faces))
bmesh.ops.translate(bm,vec=(0,0,-.33 if deck else -.025),verts=[v for v in new['geom'] if isinstance(v,bmesh.types.BMVert)])
bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
if deck:assert all(e.is_manifold for e in bm.edges)
bm.to_mesh(mesh)
bm.free()
mesh.update()
if deck:
    for label in ('Floor','Ceiling','Edge'):
        mesh.materials.append(bpy.data.materials.new(label))
    uv=mesh.uv_layers.new()
    for face in mesh.polygons:
        face.material_index=0 if face.normal.z>.9 else 1 if face.normal.z<-.9 else 2
        for i in face.loop_indices:
            v=mesh.vertices[mesh.loops[i].vertex_index].co
            uv.data[i].uv=(v.x,v.y)
obj=bpy.data.objects.new(name,mesh)
bpy.context.collection.objects.link(obj)
print('OBS welds',len(faces),obj.dimensions[:])
bpy.ops.export_scene.fbx(filepath=str(root/'ArtSource/Assets/Orion/Decks'/(name+'.fbx')),axis_forward='-Y',axis_up='Z',apply_unit_scale=True,mesh_smooth_type='FACE',add_leaf_bones=False)
