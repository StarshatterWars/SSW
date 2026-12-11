"""Fit exterior window banks from the actual Unreal hull envelopes using surface rays."""
import json
from pathlib import Path
import sys
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

args = sys.argv[sys.argv.index("--") + 1:]
audit_path, export_dir, review_dir = map(Path, args[:3])
inputs = audit_path.parent / "hulls"
export_dir.mkdir(parents=True, exist_ok=True)
review_dir.mkdir(parents=True, exist_ok=True)
audit = json.loads(audit_path.read_text(encoding="utf-8"))

# Use the authored panes on small craft when available. Orion has its own cut glazing.
exclude = {"Falcon", "Orion"}
report = {}
for name, record in audit.items():
    if name in exclude or "mesh" not in record:
        continue
    bindings = record["bindings"]
    if any(any(key in (binding["slot"] + (binding["material"] or "")).lower() for key in
               ("glass","canopy","glazing","window")) for binding in bindings):
        report[name] = {"status":"authored glazing"}
        continue
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(inputs / (name + ".fbx")))
    hull = max((o for o in bpy.context.scene.objects if o.type=="MESH" and not o.name.startswith("UCX_")),
               key=lambda o: len(o.data.polygons))
    points = [hull.matrix_world @ v.co for v in hull.data.vertices]
    bvh = BVHTree.FromPolygons(points, [list(p.vertices) for p in hull.data.polygons])
    lower = [min(v[i] for v in points) for i in range(3)]
    upper = [max(v[i] for v in points) for i in range(3)]
    size = [hi-lo for lo,hi in zip(lower,upper)]
    axis = 0 if size[0] > size[1] * 1.4 else 1
    across = 1-axis
    span = size[axis]
    height = size[2]
    center = [(lo+hi)/2 for lo,hi in zip(lower,upper)]
    narrow = min(span,size[across])
    if not (span > 0 and height > 0):
        report[name] = {"status":"invalid bounds"}
        continue
    pane_length = min(span*.008, height*.19, narrow*.031)
    pane_height = min(height*.044, pane_length*.58)
    offset = max(narrow*.00055, .000085)

    def sample(sign, run, up):
        origin = Vector(center)
        origin[axis], origin[2] = run, up
        origin[across] = upper[across]+narrow if sign>0 else lower[across]-narrow
        direction = Vector((0,0,0))
        direction[across] = -sign
        point, normal, _, _ = bvh.ray_cast(origin,direction)
        if point is not None and normal[across]*sign>.62:
            return point, normal
        return None

    verts, faces, surface, uvs = [], [], [], []
    def pane(sign, run, up):
        # Use a four-corner ray check and reject stepped/edge panels.
        mid = sample(sign,run,up)
        if not mid: return False
        coords = [(-1,-1),(1,-1),(1,1),(-1,1)]
        loops = []
        for scale in (1.17,1.):
            for x,y in coords:
                found = sample(sign,run+x*pane_length*.5*scale,up+y*pane_height*.5*scale)
                if not found: return False
                point, normal = found
                if normal.dot(mid[1]) < .94 or abs((point-mid[0]).dot(mid[1]))>offset*2.:
                    return False
                loops.append(point + normal * offset * (1. if scale>1. else 1.3))
        origin = len(verts)
        verts.extend(loops)
        pane_face = (4,5,6,7)
        ring_faces = [(a,(a+1)%4,(a+1)%4+4,a+4) for a in range(4)]
        flip = (verts[origin+5]-verts[origin+4]).cross(verts[origin+6]-verts[origin+4]).dot(mid[1]) < 0
        for j, face in enumerate(ring_faces+[pane_face]):
            ids = tuple(origin+index for index in face)
            def to_uv(index):
                span = .37 if j < 4 and index >= 4 else .5
                x,y = coords[index%4]
                return .5+span*x,.5+span*y
            tex = tuple(to_uv(index) for index in face)
            faces.append(ids[::-1] if flip else ids)
            uvs.append(tex[::-1] if flip else tex)
            surface.append(int(j==4))
        return True

    for side in (-1,1):
        banks = 0
        for row in (.69,.59,.77,.46,.35,.25):
            for station in (.39,.52,.65,.31,.72,.24,.79,.18,.84):
                run,z = lower[axis]+station*span,lower[2]+row*height
                step = pane_length*1.7
                checks = [sample(side,run+i*step,z) for i in (-1.5,-.5,.5,1.5)]
                if not all(checks):
                    continue
                if any(c[1].dot(checks[0][1])<.91 for c in checks[1:]):
                    continue
                if any(abs((c[0]-checks[0][0]).dot(checks[0][1]))>pane_height for c in checks[1:]):
                    continue
                count = sum(pane(side,run+i*step,z) for i in (-1.5,-.5,.5,1.5))
                if count:
                    banks += 1
                if banks >= (1 if record.get("small_craft") else 2):
                    break
            if banks:
                break
    if not faces:
        report[name] = {"status":"no sound surface"}
        continue
    package = f"SM_{name}_ExteriorWindows"
    mesh = bpy.data.meshes.new(package)
    mesh.from_pydata(verts, [], faces)
    mesh.update()
    windows = bpy.data.objects.new(package,mesh)
    bpy.context.collection.objects.link(windows)
    for material, color in (("FleetWindowFrame",(.032,.044,.055)),("FleetWindowGlass",(.42,.62,.77))):
        mat = bpy.data.materials.new(material)
        mat.diffuse_color = (*color,1.)
        mesh.materials.append(mat)
    uv = mesh.uv_layers.new()
    for face, points_uv, material in zip(mesh.polygons,uvs,surface):
        face.material_index = material
        for vertex_uv,index in zip(points_uv,face.loop_indices):
            uv.data[index].uv = vertex_uv
    assert all(face.area>0 for face in mesh.polygons)
    bpy.ops.object.select_all(action="DESELECT")
    windows.select_set(True)
    bpy.context.view_layer.objects.active = windows
    bpy.ops.export_scene.fbx(filepath=str(export_dir/(package+".fbx")), use_selection=True,
                            add_leaf_bones=False,bake_anim=False,mesh_smooth_type="FACE")
    if name in {"Courageous","Dragon","Goliath"}:
        bpy.context.preferences.filepaths.save_version=0
        bpy.ops.wm.save_as_mainfile(filepath=str(review_dir/(name+"Windows.blend")))
    report[name] = {"status":"fitted","panes":sum(surface),"source":record["mesh"]}
(review_dir/"window-fit.json").write_text(json.dumps(report,indent=2),encoding="utf-8")
