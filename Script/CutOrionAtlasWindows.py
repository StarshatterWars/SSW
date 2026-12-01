"""Convert confirmed planar atlas rectangles to welded apertures and separate glazing."""
from collections import defaultdict
import json
from pathlib import Path

import bmesh
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import delaunay_2d_cdt, tessellate_polygon


def cut_atlas_windows(mesh, material, uv, manifest):
    marks = json.loads(Path(manifest).read_text())
    source = BVHTree.FromBMesh(mesh)
    faces = []
    for face in mesh.faces:
        if face.material_index != 0:
            continue
        loops = list(face.loops)
        polygon = [loop[uv].uv.copy() for loop in loops]
        points = [Vector((v.x, v.y, 0.)) for v in polygon]
        triangles = tessellate_polygon([points])
        if not triangles:
            continue

        def inverse(point, polygon=polygon, loops=loops, triangles=triangles):
            for i,j,k in triangles:
                a,b,c = (polygon[n] for n in (i,j,k))
                u,v,d = b-a,c-a,point-a
                det = u.x*v.y-u.y*v.x
                if abs(det)<1.e-10:
                    continue
                s,t = (d.x*v.y-d.y*v.x)/det, (u.x*d.y-u.y*d.x)/det
                if min(s,t,1-s-t)>=-1.e-6:
                    return sum((loops[n].vert.co*w for n,w in zip((i,j,k),(1-s-t,s,t))),Vector((0,0,0)))
            return None

        faces.append((face, loops, polygon, inverse, min(v.x for v in polygon), max(v.x for v in polygon),
                      min(v.y for v in polygon), max(v.y for v in polygon)))

    by_face = defaultdict(list)
    deferred = []
    for mark in marks:
        x,y,w,h = mark['pixel']
        a,b,c,d = (x-1)/4096,(x+w+1)/4096,1-(y+h+1)/4096,1-(y-1)/4096
        rectangle = [Vector(p) for p in ((a,c),(b,c),(b,d),(a,d))]
        center = Vector(mark['uv'])
        for placement in mark['locations']:
            expected = Vector(placement['position_m'])
            normal = Vector(placement['normal'])
            for record in faces:
                face,_,_,inverse,u0,u1,v0,v1 = record
                if not (u0<a<b<u1 and v0<c<d<v1):
                    continue
                point = inverse(center)
                if point is None or (point-expected).length>.08 or abs(face.normal.dot(normal))<.995:
                    continue
                surface = [inverse(v) for v in rectangle]
                if any(p is None for p in surface):
                    continue
                # A single affine skin patch keeps the frame and glazing coplanar.
                span_u,span_v = surface[1]-surface[0],surface[3]-surface[0]
                if (surface[2]-surface[0]-span_u-span_v).length>.025 or min(span_u.length,span_v.length)<.25:
                    continue
                if min(span_u.length,span_v.length)/max(span_u.length,span_v.length)<.20:
                    continue
                direction = face.normal.copy()
                if direction.dot(normal)<0:
                    direction.negate()
                hit,_,_,_ = source.ray_cast(point+direction*1200,-direction)
                if hit is None or (hit-point).length>.10:
                    continue
                by_face[face].append((record, rectangle, surface, direction, {'pixel':mark['pixel'], **placement}))
                break
            else:
                deferred.append({'pixel':mark['pixel'], **placement})

    panes, cuts = [], []
    for original, entries in by_face.items():
        _,loops,polygon,inverse,*_ = entries[0][0]
        coordinates = list(polygon)
        vertices = [loop.vert for loop in loops]
        edges = [(i,(i+1)%len(vertices)) for i in range(len(vertices))]
        holes = []
        for _,rectangle,surface,direction,_ in entries:
            indices = list(range(len(vertices),len(vertices)+4))
            coordinates.extend(rectangle)
            vertices.extend(mesh.verts.new(p) for p in surface)
            edges.extend((indices[i],indices[(i+1)%4]) for i in range(4))
            holes.append((rectangle,indices,direction))
        points,_,triangles,origins,_,_ = delaunay_2d_cdt(coordinates,edges,[list(range(len(loops)))],1,.0000002)
        kept = []
        for tri in triangles:
            center = sum((points[i] for i in tri),Vector((0,0)))/3
            if not any(rect[0].x<center.x<rect[2].x and rect[0].y<center.y<rect[2].y for rect,_,_ in holes):
                kept.append(tri)
        if all(len(ids)==1 for ids in origins):
            present = defaultdict(int)
            for tri in kept:
                for a,b in zip(tri,tri[1:]+tri[:1]):
                    present[frozenset((origins[a][0],origins[b][0]))] += 1
            valid = all(present[frozenset(edge)] == 1 for edge in edges)
        else:
            valid = False
        if not valid:
            deferred.extend(entry[-1] for entry in entries)
            bmesh.ops.delete(mesh, geom=vertices[len(loops):], context='VERTS')
            continue
        mapped = [vertices[ids[0]] for ids in origins]
        outer_normal = original.normal.copy()
        slot = original.material_index
        bmesh.ops.delete(mesh,geom=[original],context='FACES_ONLY')
        for tri in kept:
            face = mesh.faces.new([mapped[i] for i in tri])
            face.material_index = slot
            face.normal_update()
            if face.normal.dot(outer_normal)<0:
                face.normal_flip()
            texcoords = {mapped[i]: points[i] for i in tri}
            for loop in face.loops:
                loop[uv].uv = texcoords[loop.vert]
        for _,indices,normal in holes:
            rim = [vertices[i] for i in indices]
            middle = sum((v.co for v in rim),Vector((0,0,0)))/4
            inside = [mesh.verts.new(v.co-normal*.28) for v in rim]
            apron = [mesh.verts.new(middle+(v.co-middle)*1.055-normal*.28) for v in rim]
            for i,a in enumerate(rim):
                j=(i+1)%4
                outer_edge=mesh.edges.get((a,rim[j]))
                loop=outer_edge.link_loops[0]
                strip=(a,rim[j],inside[j],inside[i])
                if loop.vert==a:
                    strip=tuple(reversed(strip))
                reveal=mesh.faces.new(strip)
                liner=mesh.faces.new((inside[j],inside[i],apron[i],apron[j]) if loop.vert==a else
                                     (inside[i],inside[j],apron[j],apron[i]))
                for face in (reveal,liner):
                    face.material_index=material
                    for k,corner in enumerate(face.loops):
                        corner[uv].uv=((k in (1,2))*.5,(k>=2)*.2)
                assert outer_edge.is_manifold and outer_edge.is_contiguous
                inner_edge=mesh.edges.get((inside[i],inside[j]))
                assert inner_edge.is_manifold and inner_edge.is_contiguous
            pane = [middle+(v.co-middle)*1.002-normal*.16 for v in rim]
            if (pane[1]-pane[0]).cross(pane[3]-pane[0]).dot(normal)<0:
                pane.reverse()
            panes.append(pane)
            u,v = rim[1].co-rim[0].co,rim[3].co-rim[0].co
            for a in (-.46,0.,.46):
                for b in (-.46,0.,.46):
                    cuts.append((middle+u*a+v*b,normal))

    tree=BVHTree.FromBMesh(mesh)
    for point,normal in cuts:
        hit,*_=tree.ray_cast(point+normal*.10,-normal,.45)
        assert hit is None, (point,hit)
    print(f'ORION_ATLAS_WINDOWS {len(panes)} welded and {len(deferred)} deferred')
    return panes,deferred


def export_glazing(panes, output):
    vertices=[v for pane in panes for v in pane]
    faces=[(i,i+1,i+2,i+3) for i in range(0,len(vertices),4)]
    mesh=bpy.data.meshes.new('OrionAtlasWindowGlazing')
    mesh.from_pydata(vertices,[],faces)
    mesh.update()
    glazing=bpy.data.objects.new(mesh.name,mesh)
    bpy.context.collection.objects.link(glazing)
    glass=bpy.data.materials.new('Atlas window glazing')
    glass.diffuse_color=(.14,.54,.69,.45)
    mesh.materials.append(glass)
    bpy.ops.object.select_all(action='DESELECT')
    glazing.select_set(True)
    bpy.context.view_layer.objects.active=glazing
    bpy.ops.export_scene.fbx(filepath=str(output),use_selection=True,object_types={'MESH'},bake_anim=False)
