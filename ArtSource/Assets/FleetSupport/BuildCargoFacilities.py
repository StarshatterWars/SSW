"""Fit cargo collars and elevated shuttle pads to exported freighter hulls in Blender."""
from pathlib import Path
import json
import sys
import bpy
import bmesh
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

ROOT = Path(__file__).resolve().parents[3]
INPUT = ROOT / "Saved/FreighterCargoPorts"
ARGS = sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else []
OUTPUT = Path(ARGS[0]) if ARGS else INPUT / "Model"
OUTPUT.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(Path.home() / ".codex/skills/blender-modeler/scripts"))
import modelkit as kit
import render_views

CARGO = ("IM2800", "IM3500", "IM4300", "TankerA", "TankerB", "QShip")
FLEET = json.loads((INPUT/"FleetHulls.json").read_text())
report = {}

def material(name, color, roughness, metal):
    return kit.material(name, color, roughness=roughness, metallic=metal, variation=.16, bump=.025)

def panel(name, size, center, mat, bevel=.012):
    obj = kit.box(name, size, center)
    obj.data.materials.append(mat)
    kit.finish(obj, bevel=bevel, segments=2)
    return obj

def export(name, parts, sockets):
    bpy.ops.object.select_all(action="DESELECT")
    for item in parts:
        item.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.convert(target="MESH")
    bpy.ops.object.join()
    obj = bpy.context.object
    obj.name = name
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    mesh=bmesh.new()
    mesh.from_mesh(obj.data)
    assert all(edge.is_manifold for edge in mesh.edges),name
    mesh.free()
    for label, pos in sockets:
        empty = bpy.data.objects.new("SOCKET_"+label, None)
        bpy.context.collection.objects.link(empty)
        empty.location = pos
        empty.select_set(True)
    bpy.ops.export_scene.fbx(filepath=str(OUTPUT/(name+".fbx")), use_selection=True,
                             object_types={"MESH","EMPTY"}, add_leaf_bones=False, bake_anim=False, mesh_smooth_type="FACE")
    return obj

def fit_internal_bay(bvh, limits, scale, family):
    (xmin,xmax),(ymin,ymax),(zmin,zmax) = limits
    span = ymax-ymin
    x_size=xmax-xmin
    target_width=min(150./(100*scale),span*.20)
    target_height=min(93./(100*scale),(zmax-zmin)*.48)
    target_depth=min(220./(100*scale),x_size*.68)
    reach=max(abs(xmin),abs(xmax))+span
    best=[]
    for factor in (1.,.85,.72):
      width,height,depth = target_width*factor,target_height*factor,target_depth*factor
      for sign in (-1,1):
        def trace(y,z,s):
            return bvh.ray_cast(Vector((s*reach,y,z)),Vector((-s,0,0)))
        for yi in range(6,59,2):
            y=ymin+span*yi/64
            for zi in range(4,25):
                z=zmin+(zmax-zmin)*zi/28
                samples=[(y+width*a,z+height*b) for a in (-.54,0.,.54) for b in (-.54,0.,.54)]
                hits=[trace(yy,zz,sign) for yy,zz in samples]
                behind=[trace(yy,zz,-sign) for yy,zz in samples]
                if not all(p is not None and n.x*sign>.24 for p,n,_,_ in hits):
                    continue
                if not all(p is not None for p,_,_,_ in behind):
                    continue
                front=[p.x*sign for p,_,_,_ in hits]
                if min((a[0].x-b[0].x)*sign for a,b in zip(hits,behind))<depth*1.10:
                    continue
                spread=max(front)-min(front)
                if spread>depth*.48:
                    continue
                mouth=max(front)+.009
                back=min(front)-depth
                score=spread+abs(y-(ymin+ymax)/2)*.06+abs(z-(zmin+zmax)/2)*.15
                best.append((score,sign,mouth,back,y,z,width,height))
      for candidate in sorted(best,key=lambda item:item[0]):
          score,sign,mouth,back,y,z,width,height=candidate
          front=[]
          for iy in range(11):
              for iz in range(11):
                  point,_,_,_=bvh.ray_cast(Vector((sign*reach,y+width*(iy/10-.5),z+height*(iz/10-.5))),
                      Vector((-sign,0,0)))
                  if point is not None:
                      front.append(point.x*sign)
          if front and max(front)-mouth<=depth*.20:
              return score,sign,max(mouth,max(front)+.009),back,y,z,width,height
      best.clear()
    raise RuntimeError((family,"No shell area can house an internal shuttle bay",limits))

def cut_shell(host, bay):
    _,sign,mouth,back,y,z,width,height = bay
    host.data.transform(host.matrix_world)
    host.matrix_world=Matrix.Identity(4)
    # Split existing faces at the aperture. BMesh keeps the original slot and UV layers.
    mesh=bmesh.new()
    mesh.from_mesh(host.data)
    planes=((0,sign*back),(0,sign*(mouth+.035)),(1,y-width/2),(1,y+width/2),(2,z-height/2),(2,z+height/2))
    for axis,coordinate in planes:
        co=Vector((0,0,0));co[axis]=coordinate
        normal=Vector((0,0,0));normal[axis]=1
        geom=[*mesh.verts,*mesh.edges,*mesh.faces]
        bmesh.ops.bisect_plane(mesh,geom=geom,dist=.00001,plane_co=co,plane_no=normal)
    removed=[]
    for face in mesh.faces:
        c=face.calc_center_median()
        if back+.00002<c.x*sign<mouth+.034 and abs(c.y-y)<width/2-.00001 and abs(c.z-z)<height/2-.00001:
            removed.append(face)
    assert removed,"The opening did not intersect the donor shell"
    bmesh.ops.delete(mesh,geom=removed,context="FACES")
    mesh.to_mesh(host.data)
    mesh.free()
    host.data.update()
    return len(removed)

for family in ARGS[1:] or sorted({row["family"] for row in FLEET.values()}):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(INPUT/(family+"-live.fbx")))
    hosts = [o for o in bpy.context.scene.objects if o.type=="MESH"]
    host=max(hosts,key=lambda o: len(o.data.vertices) if not o.name.startswith(("UCX_","UBX_","USP_","UCP_")) else -1)
    for obj in hosts:
        if obj!=host:
            bpy.data.objects.remove(obj,do_unlink=True)
    verts=[host.matrix_world @ v.co for v in host.data.vertices]
    bounds=[(min(v[i] for v in verts),max(v[i] for v in verts)) for i in range(3)]
    (xmin,xmax),(ymin,ymax),(zmin,zmax)=bounds
    length=ymax-ymin
    bvh=BVHTree.FromPolygons(verts,[list(p.vertices) for p in host.data.polygons])
    metal=material("PortArmor",(.13,.18,.22),.43,.74)
    edge=material("PortTrim",(.38,.45,.51),.34,.82)
    gasket=material("PortSeal",(.035,.043,.053),.64,.12)
    warning=material("PortMarker",(.48,.24,.055),.54,.15)
    scale=min((min(row["scale"]) for row in FLEET.values() if row["family"]==family),default=2.5)
    bay=fit_internal_bay(bvh,bounds,scale,family)
    _,bay_sign,mouth,back,bay_y,bay_z,bay_width,bay_height=bay

    sockets=[]
    parts=[]

    # An open mouth with five sealed steel faces. The skin around each wall stays in place.
    cut_faces=cut_shell(host,bay)
    bpy.ops.object.select_all(action="DESELECT")
    host.select_set(True)
    bpy.context.view_layer.objects.active=host
    bpy.ops.export_scene.fbx(filepath=str(OUTPUT/("SM_"+family+"_ShuttleBayHull.fbx")),
                             use_selection=True,add_leaf_bones=False,bake_anim=False,mesh_smooth_type="FACE")
    center=bay_sign*(mouth+back)/2
    bay_length=mouth-back
    thickness=.012
    floor=bay_z-bay_height/2
    parts.append(panel("Recessed flight floor",(bay_length,bay_width+2*thickness,thickness),
         (center,bay_y,floor-thickness/2),metal,.004))
    parts.append(panel("Pressure ceiling",(bay_length,bay_width+2*thickness,thickness),
         (center,bay_y,floor+bay_height+thickness/2),metal,.004))
    parts.append(panel("Inner pressure bulkhead",(thickness,bay_width+2*thickness,bay_height),
         (bay_sign*(back-thickness/2),bay_y,bay_z),gasket,.004))
    for sign in (-1,1):
        wall=bay_y+sign*(bay_width+thickness)/2
        parts.append(panel("Armored bay side liner",(bay_length,thickness,bay_height),
             (center,wall,bay_z),metal,.004))
        parts.append(panel("Recessed landing guide",(bay_length*.72,bay_width*.028,.004),
             (center,bay_y+sign*bay_width*.40,floor+.001),warning,.001))
        parts.append(panel("Mouth jamb",(thickness,.018,bay_height+.016),
             (bay_sign*(mouth-thickness/2),wall,bay_z),edge,.004))
    for z in (floor,floor+bay_height):
        parts.append(panel("Mouth threshold",(thickness,bay_width+.038,.018),
             (bay_sign*(mouth-thickness/2),bay_y,z),edge,.004))
    dock=bay_sign*(back+bay_length*.49)
    sockets.extend((("DeckSurface",(dock,bay_y,floor)),("DeckWidth",(dock,bay_y+bay_width/2,floor)),
                    ("DeckLength",(dock+bay_sign*bay_length/2,bay_y,floor)),
                    ("DeckExit",(bay_sign*mouth,bay_y,floor))))
    if family in CARGO:
        sockets.append(("CargoPortA",(bay_sign*mouth,bay_y,floor+bay_height*.34)))
    baked=[host.matrix_world @ v.co for v in host.data.vertices]
    cut_bvh=BVHTree.FromPolygons(baked,[list(p.vertices) for p in host.data.polygons])
    for a in (-.46,-.23,0.,.23,.46):
        for b in (.07,.28,.50,.73,.92):
            start=Vector((bay_sign*(max(abs(xmin),abs(xmax))+length),bay_y+bay_width*a,floor+bay_height*b))
            end=abs(start.x-dock)
            obstruction=cut_bvh.ray_cast(start,Vector((-bay_sign,0,0)),end)[0]
            assert obstruction is None,(family,"Blocked bay mouth",a,b,obstruction,mouth,back)
    report.setdefault(family,{"hull_bounds_m":bounds}).update(deck_m=(bay_width,bay_length,floor),
        clearance_m=bay_height,internal=True,removed_shell_faces=cut_faces)
    artifact=export("SM_"+family+"_CargoFacilities",parts,sockets)
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT/(family+"-CargoFacilities.blend")))
    if family in ("IM4300","Berents","Baikal"):
        render_views.run(str(OUTPUT),mode="shaded",res=600,views=[(family+"-port",-58,23,False),
            (family+"-deck",48,59,False)],sheet_name=family+"-Facility-Review.png")

(OUTPUT/"measured.json").write_text(json.dumps(report,indent=2),encoding="utf-8")
