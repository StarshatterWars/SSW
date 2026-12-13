"""Export watertight, tiled FBXs from the measured mezzanine trim polygons."""
import json
from pathlib import Path
import bmesh
import bpy

root = Path("D:/SSW")
qa = root / "Saved/OrionLowerDeckQA"
output = root / "ArtSource/GameFBX/OrionDeck11/MezzanineTrim"
output.mkdir(parents=True, exist_ok=True)

for row in json.loads((qa / "trim.json").read_text()):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    ax, ay = row["anchor"]
    depth = row["thickness"] / 100.0
    verts, faces, indices = [], [], {}

    def vertex(xy, z):
        x, y = xy
        pos = (round((x-ax)/100, 7), round((ay-y)/100, 7), z)
        if pos not in indices:
            indices[pos] = len(verts)
            verts.append(pos)
        return indices[pos]

    for t in row["triangles"]:
        faces.append(tuple(vertex(p, 0.0) for p in t))
        faces.append(tuple(vertex(p, -depth) for p in reversed(t)))
    for polygon in row["perimeter"]:
        for ring in polygon:
            for p, q in zip(ring, ring[1:]):
                faces.append((vertex(p,0.0),vertex(q,0.0),vertex(q,-depth),vertex(p,-depth)))
    mesh=bpy.data.meshes.new(row["asset"])
    mesh.from_pydata(verts,[],faces)
    mesh.update()
    bm=bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    assert all(e.is_manifold for e in bm.edges),row["asset"]
    bm.to_mesh(mesh)
    bm.free()
    uv=mesh.uv_layers.new(name="Deck tile metres")
    for face in mesh.polygons:
        # Tile at one metre on the top and avoid degenerate UVs on edge faces.
        for index in face.loop_indices:
            x,y,z=mesh.vertices[mesh.loops[index].vertex_index].co
            uv.data[index].uv=(x,y) if abs(face.normal.z)>.5 else (
                x if abs(face.normal.y)>abs(face.normal.x) else y,z)
    obj=bpy.data.objects.new(row["asset"],mesh)
    bpy.context.collection.objects.link(obj)
    obj.select_set(True)
    bpy.context.view_layer.objects.active=obj
    bpy.ops.export_scene.fbx(filepath=str(output/(obj.name+".fbx")), use_selection=True,
                              object_types={"MESH"},mesh_smooth_type="FACE")
