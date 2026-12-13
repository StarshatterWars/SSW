import bpy, pathlib, sys
from mathutils import Vector
from mathutils.bvhtree import BVHTree
sys.path.insert(0,r"C:/Users/Carlo/.codex/skills/blender-modeler/scripts")
import modelkit as mk
out=pathlib.Path(r"D:/SSW/ArtSource/Assets/FleetSupport")
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=r"D:/SSW/Saved/FleetSupportReview/IM1906.fbx")
host=next(o for o in bpy.context.scene.objects if o.type=="MESH")
verts=[host.matrix_world@v.co for v in host.data.vertices]
bvh=BVHTree.FromPolygons(verts,[tuple(p.vertices) for p in host.data.polygons])
mins=[min(p[i] for p in verts) for i in range(3)]
maxs=[max(p[i] for p in verts) for i in range(3)]
length=maxs[1]-mins[1]
beam=maxs[0]-mins[0]
r=min(length*.038,beam*.08)
common=mk.material("Tanker hull",(.21,.26,.31),roughness=.46,metallic=.62,variation=.13,bump=.035)
piping=mk.material("Liquid transfer manifold",(.38,.47,.54),roughness=.36,metallic=.72,variation=.14,bump=.03)
yellow=mk.material("High visibility fuel marking",(.83,.47,.07),roughness=.57,metallic=.1,variation=.12,bump=.025)
black=mk.material("Fuel lines and isolation seals",(.04,.06,.077),roughness=.65,metallic=.27,variation=.1,bump=.03)
for mat,c in ((common,(.32,.38,.43,1)),(piping,(.45,.54,.61,1)),(yellow,(.88,.55,.1,1)),(black,(.065,.09,.11,1))):mat.diffuse_color=c
for i in range(len(host.data.materials)):host.data.materials[i]=common
if not host.data.materials:host.data.materials.append(common)
mounts=[]
def pick(frac):
    trial=mins[1]+length*frac
    middle=(mins[0]+maxs[0])/2
    for j in (0,*[v for n in range(1,19) for v in (-n,n)]):
        y=trial+j*r
        for i in (0,-1,1,-2,2,-3,3,-4,4,-5,5):
            cx=middle+i*r
            if any((cx-px)**2+(y-py)**2<(3.0*r)**2 for px,py in mounts): continue
            hits=[bvh.ray_cast(Vector((cx+x,y+dy,maxs[2]+length)),Vector((0,0,-1)))[0]
                  for x in (-r,0,r) for dy in (-r,0,r)]
            if all(p is not None for p in hits) and max(p.z for p in hits)-min(p.z for p in hits)<2*r:
                mounts.append((cx,y))
                return cx,y,min(p.z for p in hits),max(p.z for p in hits)
    raise RuntimeError(f"No verified roof contact around {frac}")
def part(name,position,scale,mat):
    bpy.ops.mesh.primitive_cube_add(size=1,location=position)
    o=bpy.context.object;o.name=name;o.dimensions=scale
    bpy.ops.object.transform_apply(location=False,rotation=False,scale=True)
    o.data.materials.append(mat)
    bevel=o.modifiers.new("Formed edges","BEVEL");bevel.width=min(scale)*.2;bevel.segments=3
    return o
def tube(name,a,b,radius,material):
    a,b=Vector(a),Vector(b)
    bpy.ops.mesh.primitive_cylinder_add(vertices=24,radius=radius,depth=(b-a).length,location=(a+b)*.5)
    obj=bpy.context.object;obj.name=name;obj.rotation_euler=(b-a).to_track_quat("Z","Y").to_euler()
    obj.data.materials.append(material)

x,y,base,roof=pick(.50)
rack=roof+r*.45
part("Manifold bolted saddle",(x,y,(base+rack)*.5),(2.3*r,2.6*r,rack-base+.35*r),black)
for k in (-1,1):
    hose_y=y+k*.67*r
    tube("Topside liquid manifold",(x-1.21*r,hose_y,rack),(x+1.21*r,hose_y,rack),.28*r,piping)
    for side in (-1,1):
        tube("Locked fuel transfer coupling",(x+side*1.03*r,hose_y,rack),(x+side*1.37*r,hose_y,rack),.36*r,yellow)
        tube("Flexible replenishment hose",(x+side*.68*r,hose_y,rack-.14*r),(x+side*.68*r,hose_y+side*.64*r,rack-.46*r),.12*r,black)

for frac in (.23,.78):
    gun_x,gun_y,base,roof=pick(frac)
    z=roof+.23*r
    part("Light defense gun hardpoint",(gun_x,gun_y,(base+z)*.5),(1.55*r,1.36*r,z-base+.25*r),black)
    part("Light defense turret housing",(gun_x,gun_y,z+.25*r),(1.23*r,1.00*r,.57*r),piping)
    for side in (-1,1):
        tube("Light turret barrel",(gun_x+side*.26*r,gun_y-.22*r,z+.29*r),(gun_x+side*.26*r,gun_y-1.10*r,z+.29*r),.065*r,black)

bpy.ops.object.select_all(action="SELECT")
bpy.ops.export_scene.fbx(filepath=str(out/"SM_IM1906FleetFueller.fbx"),use_selection=True,bake_anim=False,add_leaf_bones=False)
scene=bpy.context.scene;scene.render.engine="BLENDER_WORKBENCH"
scene.display.shading.color_type="MATERIAL";scene.display.shading.light="STUDIO";scene.display.shading.show_cavity=True
scene.render.resolution_x=1280;scene.render.resolution_y=800;scene.render.resolution_percentage=100
cam=bpy.data.cameras.new("Review");obj=bpy.data.objects.new("Review",cam);scene.collection.objects.link(obj);scene.camera=obj
center=Vector([(a+b)/2 for a,b in zip(mins,maxs)])
cam.type="ORTHO";cam.clip_end=length*10
for name,offset in (("3Q",(1,-1,.70)),("Side",(1,0,.1)),("Top",(0,.001,1))):
    cam.ortho_scale=length*(1.75 if name=="Top" else 1.35)
    obj.location=center+Vector(offset)*length;obj.rotation_euler=(center-obj.location).to_track_quat("-Z","Y").to_euler()
    scene.render.filepath=str(out/f"IM1906FleetFueller-{name}.png");bpy.ops.render.render(write_still=True)
obj.location=center+Vector((1,-1,.70))*length;obj.rotation_euler=(center-obj.location).to_track_quat("-Z","Y").to_euler()
cam.ortho_scale=length*1.35
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(out/"IM1906FleetFueller.blend"))
print("FUEL MANIFOLD MOUNT",y,rack,"measured hull length",length)
