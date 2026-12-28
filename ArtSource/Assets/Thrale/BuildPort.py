"""Four author-owned Thrale quadrants to one metre-space SSW district."""
import bpy as b, json, random, math
from pathlib import Path
from mathutils import Vector
out=Path(__file__).resolve().parent
b.ops.wm.read_factory_settings(use_empty=True)
b.context.preferences.filepaths.save_version=0
rng=random.Random(171)
# sRGB swatches, class encoded in alpha for the single SSW surface shader.
palette={'Pier':('374961',0),'Glass':('23587a',1),'Bone':('c8ced1',2),
 'Copper':('c55832',3),'Beacon':('56d5ec',4),'Apron':('ffc464',4),
 'Roof':('677988',0),'Road':('252f3b',0),'Stripe':('d9b86b',2),
 'Vent':('192536',3),'Steel':('91a7b9',3),'Cargo':('467d80',3)}
verts=[];faces=[];keys=[]
for i in range(4):
    b.ops.import_scene.gltf(filepath=str(out/f'SM_ThralePort{i}.glb'))
    obj=next(o for o in b.context.selected_objects if o.type=='MESH')
    mesh=obj.data
    offset=len(verts)
    verts.extend(tuple(obj.matrix_world@v.co+Vector((0,0,148))) for v in mesh.vertices)
    for poly in mesh.polygons:
        key=mesh.materials[poly.material_index].name.split('.')[0]
        if key=='Harbour':continue # WorldScape owns ocean and curvature
        assert key in palette,key
        faces.append(tuple(offset+j for j in poly.vertices));keys.append(key)
    b.data.objects.remove(obj,do_unlink=True)
def box(x,y,z,w,d,h,k):
    a=len(verts)
    for t in (z,z+h):
        for u,v in [(-1,-1),(1,-1),(1,1),(-1,1)]:
            verts.append((x+u*w/2,y+v*d/2,t))
    for f in [(0,3,2,1),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)]:
        faces.append(tuple(a+j for j in f));keys.append(k)
blocks=json.loads((out/'buildings.json').read_text())
for x,y,w,top in blocks:
    z=top+148
    # Two louvered condensers above the recessed mechanical penthouse.
    for sign in (-1,1):
        px=x+sign*w*.212
        box(px,y,z,2.4,7,1.8,'Steel')
        for dy in (-2,0,2): box(px,y+dy,z+1.8,1.95,1.5,.15,'Vent')
    box(x,y+w*.22,z,w*.46,1.1,1.35,'Roof')
    if w>38:
        box(x-w*.22,y+w*.22,z,.46,.46,7,'Steel')
        box(x-w*.22,y+w*.22,z+7,.55,.55,.65,'Apron')
    # Keep the pad and its approach free. Work only on the occupied lots.
    box(x,y-34,.01,68,3.75,.06,'Road')
    for dx in range(-30,31,10): box(x+dx,y-34,.07,4,.21,.03,'Stripe')
    if w<41:
        for dy in (-9,-3,3,9):
            box(x+31,y+dy,.02,6,2.55,2.5,rng.choice(['Cargo','Copper','Steel']))
            box(x+31,y+dy-1.65,.02,7,.23,.05,'Stripe')
    # Recessed service entrance with projecting canopy and warning lights.
    box(x,y-(w+13)*.49,0,9,1.8,5,'Vent')
    box(x,y-(w+13)*.50,5,11,3,.65,'Steel')
    for dx in (-4,4):box(x+dx,y-(w+13)*.49-1,4,.45,.25,.5,'Beacon')
mesh=b.data.meshes.new('SM_ThralePort')
mesh.from_pydata(verts,[],faces);mesh.update()
uv=mesh.uv_layers.new(name='Facade')
colors=mesh.color_attributes.new(name='Finish',type='BYTE_COLOR',domain='CORNER')
uv=mesh.uv_layers['Facade'] # Adding a colour layer invalidates prior RNA layer handles.
for p,k in zip(mesh.polygons,keys):
    rgb,code=palette[k]
    tint=rng.uniform(.94,1.) if k in ('Glass','Roof','Pier') else 1.
    color=tuple(int(rgb[j:j+2],16)*tint/255 for j in (0,2,4))+(code/8.,)
    n=p.normal
    for li in p.loop_indices:
        v=mesh.vertices[mesh.loops[li].vertex_index].co
        u,t=(v.x,v.y) if abs(n.z)>.7 else (v.x if abs(n.y)>abs(n.x) else v.y,v.z)
        uv.data[li].uv=(u/4,t/3.8)
        colors.data[li].color_srgb=color
obj=b.data.objects.new(mesh.name,mesh)
b.context.scene.collection.objects.link(obj)
obj.select_set(True);b.context.view_layer.objects.active=obj
b.ops.object.mode_set(mode='EDIT');b.ops.mesh.select_all(action='SELECT');b.ops.mesh.delete_loose();b.ops.object.mode_set(mode='OBJECT')
mesh.calc_loop_triangles()
print('THRALE',len(blocks),len(mesh.loop_triangles),obj.dimensions[:])
assert 1900<obj.dimensions.x<2300 and 1900<obj.dimensions.y<2300
b.ops.wm.save_as_mainfile(filepath=str(out/'ThralePort.blend'))
b.ops.export_scene.fbx(filepath=str(out/'SM_ThralePort.fbx'),use_selection=True,global_scale=.01,
 mesh_smooth_type='FACE',colors_type='SRGB',bake_anim=False)
