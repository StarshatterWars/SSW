"""Fit Stormhawk decals directly to the mirrored fin surfaces."""
import json
from pathlib import Path
from mathutils import Vector


def clip(points, axis, limit, side):
    result = []
    for i, current in enumerate(points):
        previous = points[i-1]
        a = side * (previous[0][axis] - limit)
        b = side * (current[0][axis] - limit)
        if (a < 0) != (b < 0):
            result.append(tuple(x.lerp(y, a / (a-b)) for x,y in zip(previous, current)))
        if b >= 0:
            result.append(current)
    return result


def fit(hull, fleet, offset):
    atlas = json.loads((fleet/"AllianceFighters/FighterLiveries.json").read_text())["Stormhawk"]
    mesh = hull.data
    mesh.calc_loop_triangles()
    uv = mesh.uv_layers[0].data
    verts, faces, coords = [], [], []
    for badge, (left,top,right,bottom) in atlas["badges"].items():
        if badge != "T_Stormhawk_Insignia2":
            continue
        # Remove the atlas gutter and match the common Falcon tile's footprint.
        start = len(verts)
        for tri in mesh.loop_triangles:
            if mesh.materials[tri.material_index].name != "Hull":
                continue
            points = []
            for index in tri.loops:
                u,v = uv[index].uv
                x = (4096*u - left - 12)/(right-left-24)
                y = (4096*(1-v) - top - 12)/(bottom-top-24)
                s = ((496 + x*704 - 464)/791 - .5)/1.10 + .5
                t = ((3072 + y*556 - 3016)/664 - .5)/1.10 + .5
                pos = hull.matrix_world @ mesh.vertices[mesh.loops[index].vertex_index].co
                points.append((Vector((s,1-t)),pos))
            for axis in (0,1):
                points = clip(clip(points, axis, 0., 1), axis, 1., -1)
            for i in range(2,len(points)):
                patch = [points[0], points[i-1], points[i]]
                a,b,c = [p for _,p in patch]
                normal = (b-a).cross(c-a)
                if normal.length < 1.e-9:
                    continue
                # The cockpit and fuselage reuse this tile. Only the four sides
                # of the two aft fins carry a decal, including the inboard faces.
                center = (a+b+c)/3
                if abs(center.x) < 0.96 or center.y > -0.3 or abs(normal.normalized().x) < 0.85:
                    continue
                shift = normal.normalized()*offset
                faces.append(tuple(range(len(verts),len(verts)+3)))
                verts.extend(p+shift for _,p in patch)
                coords.append([tuple(st) for st,_ in patch])
        print(badge,len(verts)-start,[(round(min(p[k] for p in verts[start:]),3),round(max(p[k] for p in verts[start:]),3)) for k in range(3)])
    assert faces and min(p.x for p in verts) < -1 and max(p.x for p in verts) > 1
    return verts, faces, coords
