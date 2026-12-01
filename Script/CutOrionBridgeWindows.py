"""Cut and weld the bridge glazing strip into the same Orion hull mesh."""
import bmesh
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import delaunay_2d_cdt


def cut_bridge_windows(mesh, material, uv, *, rows=((2, 200.22, 202.95), (1, 205., 207.1)),
                       centers=(-712.9, -704.3, -695.7, -687.1), width=7.8,
                       bounds=(-717.1, -682.9, 200.1, 207.25), depth=.32,
                       ray_start=500., ray_slope_x=0.):
    source = BVHTree.FromBMesh(mesh)
    mid_x = (bounds[0]+bounds[1])/2
    windows = []
    for side in (-1, 1):
        def sample(x, z):
            hit, *_ = source.ray_cast(Vector((x, side * (ray_start+ray_slope_x*(x-mid_x)), z)), Vector((0, -side, 0)))
            assert hit is not None, (side, x, z)
            return abs(hit.y)

        base_z, top_z = bounds[2:]
        base = sample(mid_x, base_z)
        slope = (sample(mid_x, top_z) - base) / (top_z-base_z)
        slope_x = (sample(bounds[1], base_z)-sample(bounds[0], base_z))/(bounds[1]-bounds[0])

        def skin(x,z):
            return base + slope * (z - base_z) + slope_x * (x-mid_x)

        for x in bounds[:2]:
            for z in bounds[2:]:
                assert abs(sample(x, z) - skin(x,z)) < .045, (side, x, z)

        def in_bridge_skin(face):
            vertices = [v.co for v in face.verts]
            return (max(v.x for v in vertices) >= bounds[0] and min(v.x for v in vertices) <= bounds[1]
                    and max(v.z for v in vertices) >= bounds[2] and min(v.z for v in vertices) <= bounds[3]
                    and all(abs(side * v.y - skin(v.x,v.z)) < .06 for v in vertices))

        for axis, values in ((0, [x + offset for x in centers for offset in (-width / 2, width / 2)]),
                             (2, [z for _, low, high in rows for z in (low, high)])):
            normal = Vector(tuple(float(i == axis) for i in range(3)))
            for value in values:
                faces = [f for f in mesh.faces if in_bridge_skin(f)
                         and min(v.co[axis] for v in f.verts) < value < max(v.co[axis] for v in f.verts)]
                geometry = set(faces)
                for face in faces:
                    geometry.update(face.verts)
                    geometry.update(face.edges)
                bmesh.ops.bisect_plane(mesh, geom=list(geometry), dist=1e-5, plane_co=normal * value, plane_no=normal)

        clipped, frames, welds = [], [], []
        for deck, low, high in rows:
            for x in centers:
                aperture = {f for f in mesh.faces if in_bridge_skin(f)
                            and abs(f.calc_center_median().x - x) < width / 2
                            and low < f.calc_center_median().z < high}
                assert aperture, (side, deck, x)
                perimeter = {e for f in aperture for e in f.edges if any(n not in aperture for n in e.link_faces)}
                vertices = {v for edge in perimeter for v in edge.verts}
                assert all(sum(v in e.verts for e in perimeter) == 2 for v in vertices)
                inner = {v: mesh.verts.new((v.co.x, side * (skin(v.co.x,v.co.z)-depth), v.co.z)) for v in vertices}
                for edge in perimeter:
                    outer = next(loop for f in edge.link_faces if f in aperture for loop in f.loops if loop.edge == edge)
                    a, b = outer.vert, outer.link_loop_next.vert
                    face = mesh.faces.new((a, b, inner[b], inner[a]))
                    face.material_index = material
                    axis = 0 if abs(a.co.x-b.co.x) > abs(a.co.z-b.co.z) else 2
                    for loop in face.loops:
                        loop[uv].uv = (loop.vert.co[axis]*.5, loop.vert.co.y*.5)
                    frames.append((inner[a], inner[b]))
                    welds.extend(((a, b), (inner[a], inner[b])))
                clipped.extend(aperture)
                windows.append(dict(side=side, deck=deck, x=x, low=low, high=high, width=width,
                                    interiorY=side*(skin(x,(low+high)/2)-depth), slopeYPerZ=side*slope,
                                    slopeYPerX=side*slope_x))

        x0, x1, z0, z1 = bounds
        coordinates = [Vector(p) for p in ((x0,z0), (x1,z0), (x1,z1), (x0,z1))]
        original = [mesh.verts.new((p.x, side*(skin(p.x,p.y)-depth), p.y)) for p in coordinates]
        index = {v: i for i, v in enumerate(original)}
        constraints = [(0,1), (1,2), (2,3), (3,0)]
        for a, b in frames:
            for v in (a, b):
                if v not in index:
                    index[v] = len(original)
                    original.append(v)
                    coordinates.append(Vector((v.co.x, v.co.z)))
            constraints.append((index[a], index[b]))
        points, _, triangles, origins, _, _ = delaunay_2d_cdt(coordinates, constraints, [], 0, .00003)
        liner = [original[ids[0]] if ids else mesh.verts.new((p.x, side*(skin(p.x,p.y)-depth), p.y))
                 for p, ids in zip(points, origins)]
        for triangle in triangles:
            x, z = (sum(points[i][axis] for i in triangle)/3 for axis in (0, 1))
            if any(low < z < high for _, low, high in rows) and any(abs(x-c) < width/2 for c in centers):
                continue
            face = mesh.faces.new([liner[i] for i in triangle])
            face.material_index = material
            face.normal_update()
            if face.normal.y * side > 0:
                face.normal_flip()
            for loop in face.loops:
                loop[uv].uv = (loop.vert.co.x*.5, loop.vert.co.z*.5)
        bmesh.ops.delete(mesh, geom=clipped, context='FACES')
        for a, b in welds:
            edge = mesh.edges.get((a, b))
            assert edge and edge.is_manifold and edge.is_contiguous, (a.co, b.co)

    target = BVHTree.FromBMesh(mesh)
    for pane in windows:
        side = pane['side']
        z0 = (pane['low'] + pane['high'])/2
        for dx in (-.46, 0., .46):
            for dz in (-.46, 0., .46):
                z = z0 + dz*(pane['high']-pane['low'])
                x = pane['x'] + dx*width
                hit, *_ = target.ray_cast(Vector((x, side*(ray_start+ray_slope_x*(x-mid_x)), z)), Vector((0,-side,0)))
                y = pane['interiorY'] + pane['slopeYPerZ']*(z-z0) + pane['slopeYPerX']*(x-pane['x'])
                assert hit is None or side * (hit.y-y) < -.08, (pane, x, z, hit)
    return windows
