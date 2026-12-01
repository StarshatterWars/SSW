"""Close the aft skin behind both Orion recovery-bay antenna arrays."""
import bmesh
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import delaunay_2d_cdt


def seal_pair(mesh, material, uv, x_min, x_max, edge_count):
    def near_back(vertex):
        x, y, z = vertex.co
        return x_min < x < x_max and 202.8 < abs(y) < 315.9 and -20.35 < z < 14

    bmesh.ops.remove_doubles(mesh, verts=[v for v in mesh.verts if near_back(v)], dist=.003)
    for side in (-1, 1):
        remaining = {e for e in mesh.edges if e.is_boundary and all(near_back(v) and v.co.y * side > 0 for v in e.verts)}
        loops = []
        while remaining:
            seed = remaining.pop()
            connected, stack = {seed}, [seed]
            while stack:
                for vertex in stack.pop().verts:
                    neighbors = {e for e in vertex.link_edges if e in remaining}
                    connected.update(neighbors)
                    remaining.difference_update(neighbors)
                    stack.extend(neighbors)
            vertices = {vertex for e in connected for vertex in e.verts}
            if max(v.co.y for v in vertices) - min(v.co.y for v in vertices) > 110 and len(connected) == len(vertices):
                loops.append(connected)
        boundary, = loops
        assert len(boundary) == edge_count, (side, len(boundary))
        assert all(sum(e in boundary for e in v.link_edges) == 2 for e in boundary for v in e.verts)

        cap, = bmesh.ops.holes_fill(mesh, edges=list(boundary), sides=0)['faces']
        cap.normal_update()
        direction = cap.normal.copy()
        rim = list(cap.verts)
        indices = list(range(len(rim)))
        outline = list(zip(indices, indices[1:] + indices[:1]))
        if edge_count == 14:
            # The antenna pocket has a stepped lip. A recessed center joins
            # that three-dimensional rim without projecting steps onto one another.
            center = sum((v.co for v in rim), Vector()) / len(rim)
            center.x = -317.25
            rim.append(mesh.verts.new(center))
            triangles = [(i, j, len(indices)) for i, j in outline]
            origins = [[i] for i in range(len(rim))]
        else:
            coords = [Vector((v.co.y, v.co.z)) for v in rim]
            _, _, triangles, origins, _, _ = delaunay_2d_cdt(coords, outline, [indices], 1, .00001)
            assert triangles and all(len(ids) == 1 for ids in origins)
        bmesh.ops.delete(mesh, geom=[cap], context='FACES_ONLY')
        for tri in triangles:
            face = mesh.faces.new([rim[origins[i][0]] for i in tri])
            face.normal_update()
            if edge_count != 14 and face.normal.dot(direction) < 0:
                face.normal_flip()
            assert face.calc_area() > .000001
            face.material_index = material
            for corner in face.loops:
                vertex = corner.vert.co
                corner[uv].uv = ((vertex.y + .012 * vertex.x) * .5, (vertex.z + .023 * vertex.x) * .5)
        assert all(e.is_manifold and e.is_contiguous for e in boundary)


def seal_recovery_backs(mesh, material, uv):
    seal_pair(mesh, material, uv, -371, -355, 18)
    seal_pair(mesh, material, uv, -318, -315.8, 14)
    tree = BVHTree.FromBMesh(mesh)
    for side in (-1, 1):
        for y in (210, 240, 259, 280, 310):
            for z in (-17, -10, 0, 10, 13):
                hit, *_ = tree.ray_cast(Vector((-354, side*y, z)), Vector((-1, 0, 0)), 19.)
                assert hit is not None, (side, y, z)
        for y in (295, 301, 307, 311, 314):
            for z in (-15, -10, 0, 8, 12):
                hit, *_ = tree.ray_cast(Vector((-314, side*y, z)), Vector((-1, 0, 0)), 5.)
                assert hit is not None, (side, y, z)
    print('ORION_RECOVERY_BACKS four aft hull boundaries welded and 100 closure rays passed')
