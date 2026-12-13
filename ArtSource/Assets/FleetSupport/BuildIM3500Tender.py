import bpy, math, pathlib, json, sys
from mathutils import Vector
from mathutils.bvhtree import BVHTree
kit=pathlib.Path(r"C:/Users/Carlo/.codex/skills/blender-modeler/scripts")
sys.path.insert(0,str(kit))
import modelkit as mk

out=pathlib.Path(r"D:/SSW/ArtSource/Assets/FleetSupport")
out.mkdir(exist_ok=True,parents=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=r"D:/SSW/ArtSource/Assets/IM3500/IM3500.fbx")
hull=next(o for o in bpy.context.scene.objects if o.type=="MESH")
hull.name="IM3500 donor hull"
# Preserve the donor's unit scale and origin so the new FBX aligns with existing hull hardpoints.
bpy.context.view_layer.update()
vertices=[hull.matrix_world @ v.co for v in hull.data.vertices]
bvh=BVHTree.FromPolygons(vertices,[list(p.vertices) for p in hull.data.polygons])
armour=mk.material("Tender armour",(.13,.19,.26),roughness=.43,metallic=.75,variation=.13,bump=.035)
dark=mk.material("Docking seal",(.035,.055,.075),roughness=.68,metallic=.22,variation=.12,bump=.035)
edge=mk.material("Docking ring",(.37,.43,.49),roughness=.35,metallic=.8,variation=.1,bump=.03)
stripe=mk.material("Service markings",(.73,.42,.065),roughness=.56,metallic=.12,variation=.12,bump=.025)
base=mk.material("IM3500 hull preview",(.21,.25,.28),roughness=.43,metallic=.65,variation=.15,bump=.03)
for i in range(len(hull.data.materials)):
    hull.data.materials[i]=base
if not hull.data.materials:
    hull.data.materials.append(base)

def side(y,z,sign):
    hit,_,_,_=bvh.ray_cast(Vector((sign*.5,y,z)),Vector((-sign,0,0)))
    return hit.x if hit else None

def mesh(name, verts, faces, material):
    data=bpy.data.meshes.new(name)
    data.from_pydata(verts,[],faces);data.update()
    item=bpy.data.objects.new(name,data)
    bpy.context.collection.objects.link(item)
    item.data.materials.append(material)
    return item

def plate(name, y0, y1, z0, z1, sign, material):
    points=[(y0,z0),(y1,z0),(y1,z1),(y0,z1)]
    hits=[side(y,z,sign) for y,z in points]
    center=side((y0+y1)/2,(z0+z1)/2,sign)
    if any(v is None for v in hits) or center is None or max(hits+[center])-min(hits+[center])>.017:
        return False
    verts=[(x+sign*depth,y,z) for depth in (-.003,.004) for x,(y,z) in zip(hits,points)]
    faces=[(3,2,1,0),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)]
    if sign<0: faces=[tuple(reversed(f)) for f in faces]
    item=mesh(name,verts,faces,material)
    mod=item.modifiers.new("Formed edges","BEVEL");mod.width=.001;mod.segments=2
    return True

stations=[n*.026 for n in range(-9,10)]
levels=[-.078,-.052,-.026,0,.02]
best=None
for y in stations:
    if abs(y)>.17: continue
    for z in levels:
        for sign in (-1,1):
            hits=[side(y+dy,z+dz,sign) for dy in (-.014,0,.014) for dz in (-.014,0,.014)]
            if any(v is None for v in hits): continue
            approach=[side(y+.019*math.cos(t*math.tau/48),z+.019*math.sin(t*math.tau/48),sign)
                for t in range(48)]
            if any(x is not None and x*sign>hits[4]*sign+.018 for x in approach): continue
            flat=max(hits)-min(hits)
            score=flat+.4*abs(y)+.2*abs(z+.026)
            if best is None or score<best[0]:
                best=(score,y,z,sign,hits)
assert best is not None, "No uninterrupted side patch for the docking collar"
_,cy,cz,sgn,hits=best
skin=hits[4]
count=0
for sign in (-1,1):
    for idx,y in enumerate(stations):
        for z in (-.053,-.023,.007):
            if sign==sgn and abs(y-cy)<.047 and abs(z-cz)<.04: continue
            count+=plate(f"Armour {sign} {idx} {z}",y-.0115,y+.0115,z-.011,z+.011,sign,armour)
assert count>=8, f"Only {count} armour mounts fit"
ring_radius=.020
approach=[side(cy+.019*math.cos(t*math.tau/48),cz+.019*math.sin(t*math.tau/48),sgn) for t in range(48)]
assert all(x is None or x*sgn<=skin*sgn+.018 for x in approach)

def annulus(name, x0, x1, outer, inner, mat):
    segments=32
    verts=[(x,cy+r*math.cos(t*2*math.pi/segments),cz+r*math.sin(t*2*math.pi/segments))
           for x,r in ((x0,outer),(x1,outer),(x1,inner),(x0,inner)) for t in range(segments)]
    faces=[]
    for loop in range(4):
        for i in range(segments):
            j=(i+1)%segments
            faces.append((loop*segments+i,loop*segments+j,((loop+1)%4)*segments+j,((loop+1)%4)*segments+i))
    if x1<x0: faces=[tuple(reversed(f)) for f in faces]
    part=mesh(name,verts,faces,mat)
    mod=part.modifiers.new("Machined edge","BEVEL");mod.width=.0005;mod.segments=2

inner_skin=min(hits) if sgn==1 else max(hits)
outboard=max(v.x*sgn for v in vertices)
face=sgn*(outboard+.012)
assert face*sgn>outboard+.010
annulus("Collar mounting saddle",inner_skin-sgn*.004,skin+sgn*.028,.022,.012,armour)
annulus("Telescoping service tunnel",skin+sgn*.024,face,.017,.012,armour)
for station in (.038,.065,.089):
    x=skin+sgn*station
    if x*sgn<face*sgn-.004:
        annulus("Service tunnel stiffener",x-sgn*.002,x+sgn*.002,.019,.016,edge)
annulus("Docking flange",face-sgn*.003,face+sgn*.003,ring_radius,.013,edge)
annulus("Docking gasket",face+sgn*.002,face+sgn*.004,.0145,.012,dark)
annulus("Recessed hatch",face-sgn*.009,face-sgn*.007,.013,.0002,dark)
for offset in (-.024,.024):
    plate("Safety yellow collar marking",cy+offset-.003,cy+offset+.003,cz-.012,cz+.012,sgn,stripe)
bpy.ops.object.select_all(action="SELECT")
bpy.ops.export_scene.fbx(filepath=str(out/"SM_IM3500RepairTender.fbx"), use_selection=True,
    add_leaf_bones=False, bake_anim=False)
# Render fixed side/three-quarter views of the integration at donor scale.
for img in list(bpy.data.images):
    if img.users==0:
        bpy.data.images.remove(img)
bpy.context.preferences.filepaths.save_version=0
scene=bpy.context.scene
scene.render.engine="BLENDER_WORKBENCH"
scene.display.shading.light="STUDIO"
scene.display.shading.color_type="MATERIAL"
for mat, color in ((armour,(.15,.25,.38,1)),(base,(.46,.49,.53,1)),(dark,(.07,.08,.1,1)),(edge,(.67,.72,.76,1)),(stripe,(.85,.53,.1,1))):
    mat.diffuse_color=color
scene.display.shading.show_cavity=True
scene.display.shading.cavity_type="BOTH"
scene.render.resolution_x=1280
scene.render.resolution_y=800
scene.render.resolution_percentage=100
data=bpy.data.cameras.new("Review")
camera=bpy.data.objects.new("Review",data)
scene.collection.objects.link(camera);scene.camera=camera
data.type="ORTHO";data.ortho_scale=.77
data.clip_end=10
look=Vector((0,0,-.032))
for name,position in (("3Q",(sgn*.72,-.74,.44)),("Side",(sgn*.9,0,.055)),("Top",(sgn*.03,0,.9))):
    camera.location=position
    camera.rotation_euler=(look-camera.location).to_track_quat("-Z","Y").to_euler()
    scene.render.filepath=str(out/f"IM3500RepairTender-{name}.png")
    bpy.ops.render.render(write_still=True)
camera.location=(sgn*.72,-.74,.44)
camera.rotation_euler=(look-camera.location).to_track_quat("-Z","Y").to_euler()
bpy.ops.wm.save_as_mainfile(filepath=str(out/"IM3500RepairTender.blend"))
(out/"IM3500RepairTender-measured.json").write_text(json.dumps({"units":"IM3500 FBX source units","hull_length":.63821048,
    "conforming_armour_panels":count,"collar_center_yz":[cy,cz],"collar_outboard_face":face,"donor_outboard_extent":outboard,"clearance":face*sgn-outboard,"approach_samples":len(approach),
    "hull_ray_samples":hits,"collar_outer_radius":.024,"collar_throat_radius":.012},indent=2))
print("MEASURED ARMOUR",count,"COLLAR",cy,cz,sgn,hits)
