import math, pathlib, sys
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree
sys.path.insert(0,r"C:/Users/Carlo/.codex/skills/blender-modeler/scripts")
import modelkit as mk

out=pathlib.Path(r"D:/SSW/ArtSource/Assets/FleetSupport")
source=pathlib.Path(r"D:/SSW/Saved/FleetSupportReview/Berents.fbx")
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(source))
host=next(o for o in bpy.context.scene.objects if o.type=="MESH")
verts=[host.matrix_world@v.co for v in host.data.vertices]
hull=BVHTree.FromPolygons(verts,[tuple(p.vertices) for p in host.data.polygons])
gray=mk.material("Frigate gunmetal",(.24,.29,.33),roughness=.43,metallic=.62,variation=.13,bump=.04)
ivory=mk.material("Medical hull ceramic",(.72,.78,.82),roughness=.4,metallic=.22,variation=.12,bump=.035)
teal=mk.material("Medical identification",(.05,.49,.55),roughness=.45,metallic=.15,variation=.11,bump=.025)
dark=mk.material("Airlock seals",(.045,.065,.082),roughness=.56,metallic=.38,variation=.12,bump=.03)
for i in range(len(host.data.materials)): host.data.materials[i]=gray
if not host.data.materials: host.data.materials.append(gray)
for mat,c in ((gray,(.25,.3,.35,1)),(ivory,(.8,.85,.89,1)),(teal,(.03,.57,.63,1)),(dark,(.055,.08,.105,1))):
    mat.diffuse_color=c

def stone(name,loc,size,mat,bevel):
    bpy.ops.mesh.primitive_cube_add(size=1,location=loc)
    o=bpy.context.object
    o.name=name;o.dimensions=size
    bpy.ops.object.transform_apply(location=False,rotation=False,scale=True)
    o.data.materials.append(mat)
    mod=o.modifiers.new("Formed corner","BEVEL");mod.width=bevel;mod.segments=3
    norm=o.modifiers.new("Panel normals","WEIGHTED_NORMAL")
    return o

def top(x,y):
    p,_,_,_=hull.ray_cast(Vector((x,y,2)),Vector((0,0,-1)))
    return p.z if p else None

stations=[]
for y in (-1.56,-1.04,-.52,0,.52,1.04,1.56,2.08):
    hits=[top(x,y+dy) for x in (-.19,0,.19) for dy in (-.19,0,.19)]
    if any(z is None for z in hits) or max(hits)-min(hits)>.28: continue
    stations.append((y,min(hits),max(hits)))
assert len(stations)>=2,"Insufficient deck contact for treatment modules"
chosen=[stations[0],stations[-1]]
for idx,(y,lo,hi) in enumerate(chosen):
    bed=hi+.04
    stone(f"Treatment module {idx+1} mounting frame",(0,y,(lo+bed)/2),(.48,.44,bed-lo+.10),dark,.035)
    stone(f"Treatment module {idx+1}",(0,y,bed+.12),(.62,.61,.26),ivory,.075)
    stone(f"Medical identification crossbar {idx+1}",(0,y,bed+.251),(.34,.065,.014),teal,.004)
    for direction in (-1,1):
        stone("Medical identification stem",(0,y+direction*.096,bed+.251),(.065,.127,.014),teal,.004)
    for side in (-1,1):
        stone("Medical flank inset",(side*.306,y,bed+.13),(.021,.24,.12),teal,.008)
        stone("Pressure service connection",(side*.307,y+.20,bed+.10),(.03,.063,.065),dark,.009)

# Short dorsal transfer airlock on a third measured contact station.
mid=min(stations,key=lambda row:abs(row[0]))
y,lo,hi=mid
if all(abs(y-row[0])>.42 for row in chosen):
    stone("Patient-transfer airlock footing",(0,y,(lo+hi)/2),(.32,.28,hi-lo+.15),dark,.028)
    stone("Patient-transfer airlock",(0,y,hi+.14),(.35,.31,.24),ivory,.05)
    stone("Patient-transfer hatch",(0,y,hi+.267),(.22,.15,.024),teal,.02)
if not any(o.name=="Patient-transfer hatch" for o in bpy.context.scene.objects):
    y,lo,hi=chosen[-1]
    stone("Patient-transfer hatch frame",(0,y+.215,hi+.289),(.23,.13,.036),dark,.011)
    stone("Patient-transfer hatch face",(0,y+.215,hi+.309),(.19,.10,.018),ivory,.007)
bpy.ops.object.select_all(action="SELECT")
bpy.ops.export_scene.fbx(filepath=str(out/"SM_AkbharMedicalFrigate.fbx"),use_selection=True,bake_anim=False,add_leaf_bones=False)
scene=bpy.context.scene;scene.render.engine="BLENDER_WORKBENCH"
scene.display.shading.color_type="MATERIAL";scene.display.shading.light="STUDIO";scene.display.shading.show_cavity=True
scene.render.resolution_x=1280;scene.render.resolution_y=800;scene.render.resolution_percentage=100
cam_data=bpy.data.cameras.new("Review");camera=bpy.data.objects.new("Review",cam_data);scene.collection.objects.link(camera);scene.camera=camera
cam_data.type="ORTHO";cam_data.ortho_scale=9.6
for view,position in (("3Q",(8,-9,6)),("Side",(9,0,1.5)),("Top",(0,.001,10))):
    cam_data.ortho_scale=13.5 if view=="Top" else 9.6
    camera.location=position;camera.rotation_euler=(-camera.location).to_track_quat("-Z","Y").to_euler()
    scene.render.filepath=str(out/f"AkbharMedicalFrigate-{view}.png");bpy.ops.render.render(write_still=True)
cam_data.ortho_scale=9.6
camera.location=(8,-9,6);camera.rotation_euler=(-camera.location).to_track_quat("-Z","Y").to_euler()
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(out/"AkbharMedicalFrigate.blend"))
print("MEDICAL MOUNT RAY CHECK",chosen,mid)
