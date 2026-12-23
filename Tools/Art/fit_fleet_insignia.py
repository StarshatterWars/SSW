"""Fit two UV-mapped faction insignia patches to each audited live hull."""
import json
from pathlib import Path
import sys
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

audit_file, output = map(Path,sys.argv[sys.argv.index("--")+1:sys.argv.index("--")+3])
audit=json.loads(audit_file.read_text(encoding="utf-8"))
output.mkdir(parents=True,exist_ok=True)
report={}
for name,record in audit.items():
    if len(sys.argv) > sys.argv.index("--")+3 and name not in sys.argv[sys.argv.index("--")+3:]:
        continue
    # The Falcon uses UV-matched high-resolution badges independent of the paint.
    if name in {"Falcon","Orion"} or "mesh" not in record:
        continue
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(audit_file.parent/"hulls"/(name+".fbx")))
    hull=max((o for o in bpy.context.scene.objects if o.type=="MESH" and not o.name.startswith("UCX_")),
             key=lambda o:len(o.data.polygons))
    verts=[hull.matrix_world@v.co for v in hull.data.vertices]
    bvh=BVHTree.FromPolygons(verts,[list(p.vertices) for p in hull.data.polygons])
    lo=[min(v[k] for v in verts) for k in range(3)]
    hi=[max(v[k] for v in verts) for k in range(3)]
    dimensions=[b-a for a,b in zip(lo,hi)]
    main=0 if dimensions[0]>dimensions[1]*1.4 else 1
    cross=1-main
    offset=max(min(dimensions[:2])*.00075,.0001)
    patch_vert, patch_faces, patch_uv=[],[],[]
    targets=[(cross,1),(cross,-1),(2,1)]
    if name == "Stormhawk":
        sys.path.insert(0,str(Path(__file__).parent))
        from stormhawk_roundel import fit
        patch_vert, patch_faces, patch_uv = fit(hull, output.parent, offset)
        targets = []
    for side_axis,sign in targets:
        if side_axis==2 and patch_faces:
            continue
        up=cross if side_axis==2 else 2
        width=min(dimensions[main]*.078,dimensions[up]*.55)
        locations=((a,b) for b in (.40,.48,.31,.58,.65,.74,.25,.81)
                   for a in (.36,.49,.43,.55,.62,.27,.70,.77,.18))
        locations=tuple(locations)
        def get_hit(u,v):
            origin=Vector((0,0,0))
            origin[side_axis]=hi[side_axis]+1 if sign>0 else lo[side_axis]-1
            origin[main]=u
            origin[up]=v
            direction=Vector((0,0,0))
            direction[side_axis]=-sign
            point,normal,_,_=bvh.ray_cast(origin,direction)
            return (point,normal) if point is not None and normal[side_axis]*sign>.53 else None
        placed=False
        for shrink in (1.,.78,.56,.38,.26,.18):
            half=width*shrink*.5
            for a,b in locations:
                u=lo[main]+a*dimensions[main]
                v=lo[up]+b*dimensions[up]
                middle=get_hit(u,v)
                if not middle: continue
                points=[get_hit(u+half*x,v+half*y) for y in (-1,0,1) for x in (-1,0,1)]
                if not all(points):continue
                if any(n.dot(middle[1])<.85 for _,n in points):continue
                if any(abs((p-middle[0]).dot(middle[1]))>max(offset*3.,half*.14) for p,_ in points):continue
                base=len(patch_vert)
                patch_vert.extend(p+n*offset for p,n in points)
                for indices in ((0,1,4,3),(1,2,5,4),(3,4,7,6),(4,5,8,7)):
                    face=[base+i for i in indices]
                    uvs=[((i%3)*.5 if sign>0 else 1-(i%3)*.5,(i//3)*.5) for i in indices]
                    if (patch_vert[face[1]]-patch_vert[face[0]]).cross(patch_vert[face[2]]-patch_vert[face[0]]).dot(middle[1])<0:
                        face.reverse()
                        uvs.reverse()
                    patch_faces.append(face)
                    patch_uv.append(uvs)
                placed=True
                break
            if placed:break
    if not patch_faces:
        report[name]=0
        continue
    asset=f"SM_{name}_FactionInsignia"
    mesh=bpy.data.meshes.new(asset)
    mesh.from_pydata(patch_vert,[],patch_faces)
    mesh.update()
    emblem=bpy.data.objects.new(asset,mesh)
    bpy.context.collection.objects.link(emblem)
    mesh.materials.append(bpy.data.materials.new("FleetFactionInsignia"))
    uv=mesh.uv_layers.new()
    for polygon,texcoords in zip(mesh.polygons,patch_uv):
        for index,coord in zip(polygon.loop_indices,texcoords):
            uv.data[index].uv=coord
    bpy.ops.object.select_all(action="DESELECT")
    emblem.select_set(True)
    bpy.context.view_layer.objects.active=emblem
    bpy.ops.export_scene.fbx(filepath=str(output/(asset+".fbx")),use_selection=True,
                            add_leaf_bones=False,bake_anim=False,mesh_smooth_type="FACE")
    report[name]=4 if name == "Stormhawk" else len(patch_faces)//4
report_file = audit_file.parent/"emblem-fit.json"
if len(sys.argv) > sys.argv.index("--")+3:
    report = {**json.loads(report_file.read_text()), **report}
report_file.write_text(json.dumps(report,indent=2),encoding="utf-8")
