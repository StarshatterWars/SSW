"""Replace the original triangular recovery-bay aerials with cylindrical masts."""
import bmesh
from mathutils import Matrix, Vector


def replace_recovery_antennas(mesh, material, uv):
    scan = mesh.copy()
    bmesh.ops.remove_doubles(scan, verts=list(scan.verts), dist=.003)
    pending = set(scan.verts)
    aerials = []
    while pending:
        seed = pending.pop()
        component, stack = [seed], [seed]
        while stack:
            vertex = stack.pop()
            for edge in vertex.link_edges:
                neighbor = edge.other_vert(vertex)
                if neighbor in pending:
                    pending.remove(neighbor)
                    component.append(neighbor)
                    stack.append(neighbor)
        points = [v.co.copy() for v in component]
        x0, x1 = min(v.x for v in points), max(v.x for v in points)
        if (len(points) not in (4, 7, 10, 23) or not -343 < x0 < -314 or x1-x0 < 160
                or not all(303 < abs(v.y) < 330 and -23 < v.z < 20 for v in points)):
            continue
        base_points = [v for v in points if v.x < x0+1.5]
        end_points = [v for v in points if v.x > x1-1.5]
        base = sum(base_points, Vector())/len(base_points)
        tip = sum(end_points, Vector())/len(end_points)
        aerials.append((points, base, tip))
    scan.free()
    assert len(aerials) == 10 and sum(base.y < 0 for _,base,_ in aerials) == 5

    source_points = [v for points,_,_ in aerials for v in points]
    original = [v for v in mesh.verts if any((v.co - p).length_squared < .003**2 for p in source_points)]
    assert original
    bmesh.ops.delete(mesh, geom=original, context='VERTS')

    def cylinder(start, end, radius):
        direction = end-start
        transform = (Matrix.Translation((start+end)*.5)
                     @ direction.to_track_quat('Z', 'Y').to_matrix().to_4x4())
        result=bmesh.ops.create_cone(mesh, cap_ends=True, cap_tris=False, segments=20,
                                    radius1=radius, radius2=radius, depth=direction.length, matrix=transform)
        vertices=set(result['verts'])
        for face in {f for v in vertices for f in v.link_faces}:
            face.material_index=material
            face.smooth=len(face.verts)==4
            for corner in face.loops:
                local=transform.inverted() @ corner.vert.co
                corner[uv].uv=(local.x*.4,local.z*.4+local.y*.18)
        assert all(edge.is_manifold for v in vertices for edge in v.link_edges)

    lights=[]
    for _,base,tip in sorted(aerials,key=lambda entry:(entry[1].y>0,entry[1].z)):
        axis=(tip-base).normalized()
        main_end=base.lerp(tip,.59)
        extension_end=base.lerp(tip,.92)
        cylinder(base-axis*1.25, base+axis*5., 2.45)
        cylinder(base, main_end, 1.18)
        cylinder(main_end-axis*.18,extension_end, .79)
        cylinder(extension_end-axis*.18,tip, .52)
        cylinder(tip-axis*.95,tip+axis*.70, .85)
        lights.append({'position_m':list(tip+axis*.57), 'lamp_radius_m':.72})
    print('ORION_RECOVERY_ANTENNAS replaced 10 legacy aerials with capped cylindrical masts')
    return lights
