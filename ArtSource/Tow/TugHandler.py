"""Bake the existing seated pose into a single non-ticking handler in TugFrame space."""
import bpy as b
from pathlib import Path
from mathutils import Matrix,Vector
from math import pi
base=Path(__file__).resolve().parent
b.ops.wm.read_factory_settings(use_empty=True)
def read(name):
    qa=base.parents[1]/'Saved/OrionQA'
    folder=qa if name=='MH_OrionPilot' else qa/'FlightSuits' if name.startswith('SKM_Orion') else base.parent/'FlightSuits'/'Rig'
    b.ops.import_scene.fbx(filepath=str(folder/(name+'.fbx')),use_anim=name.startswith('A_'))
    if name=='MH_OrionPilot':
        return next(o for o in b.context.selected_objects if o.type=='MESH' and o.name.endswith('LOD2'))
    return next(o for o in b.context.selected_objects if o.type==('ARMATURE' if name.startswith('A_') else 'MESH'))
rig=read('A_OrionCockpitSeated')
b.context.scene.frame_set(2)
pieces=[]
for name in ['SKM_OrionFlightArmorBody','SKM_OrionFlightBoots','MH_OrionPilot','SM_Pilot_PressureHelmet']:
    o=read(name)
    if name.startswith('SKM') or name=='MH_OrionPilot':
        o.data.materials.clear()
        o.data.materials.append(b.data.materials.new({'SKM_OrionFlightArmorBody':'DeckHandler','SKM_OrionFlightBoots':'HandlerBoots','MH_OrionPilot':'BlackLiner'}[name]))
        mod=next(m for m in o.modifiers if m.type=='ARMATURE')
        mod.object=rig
        b.context.view_layer.update()
        b.context.view_layer.objects.active=o
        b.ops.object.modifier_apply(modifier=mod.name)
    else:
        bone=rig.pose.bones['head']
        o.matrix_world=rig.matrix_world@bone.matrix@bone.bone.matrix_local.inverted()@rig.matrix_world.inverted()@o.matrix_world
    mat=o.matrix_world.copy()
    o.parent=None
    o.matrix_world=Matrix.Identity(4)
    # Facing -X toward steering wheel. Lean forward from hips.
    mount=Matrix.Translation((-2.305,.742,1.119))@Matrix.Rotation(-pi/2,4,'Z')
    for v in o.data.vertices:
        p=mat@v.co-Vector((-.0062,-.0296,.6352))
        if p.z>0:
            p.y-=min(.14,p.z*.32)
        q=mount@p
        # Seat cushion at 1.00 m. Leave the soles on the footwell.
        q.z-=.032*min(1,max(0,(q.z-.75)/.25))
        if name.startswith('SM_'):
            pivot=Vector((-2.42,.77,1.835))
            q=pivot+Matrix.Rotation(-.42,3,'Y')@(q-pivot)
        elif q.z>1.16 and q.x<-2.54:
            # Bring wrists to the two ends of the steering diameter.
            right=q.y>.73
            reach=min(1,max(0,(-q.x-2.54)/.21))
            q+=reach*(Vector((.092,-.012,-.046)) if right else Vector((.073,-.06,.03)))
            if q.x<-2.76:
                # Curl the fingertips down and around the rim.
                d=max(0,-q.x-2.796)
                if d>0:
                    from math import sin,cos
                    a=min(d/.045,2.75)
                    q.x=-2.796-.045*sin(a)
                    q.z-=.046*(1-cos(a))
        v.co=q
    o.data.update()
    print('BOUNDS',name,[(round(min(v.co[i] for v in o.data.vertices),3),round(max(v.co[i] for v in o.data.vertices),3)) for i in range(3)])
    pieces.append(o)
# Reuse the Pilot fitting export. Bake the face to the same transform as
# the pressure helmet. Keep the mid-detail head and eyes, without a live rig.
import bmesh
path=base.parents[1]/'Saved/OrionQA/FlightSuits/SKM_MH_OrionPilot_FaceMesh.fbx'
b.ops.import_scene.fbx(filepath=str(path),use_anim=False)
face=next(o for o in b.context.selected_objects if o.type=='MESH' and len(o.data.vertices)==4063)
b.context.view_layer.update()
rest=face.matrix_world.copy()
transform=rig.matrix_world@bone.matrix@bone.bone.matrix_local.inverted()@rig.matrix_world.inverted()@face.matrix_world
face.parent=None
face.matrix_world=Matrix.Identity(4)
mesh=bmesh.new()
mesh.from_mesh(face.data)
# Clip the neck and shoulder extension in rest space, before head rotation.
bmesh.ops.delete(mesh,geom=[f for f in mesh.faces if f.material_index>3 or (rest@f.calc_center_median()).z<1.65],context='FACES')
for v in mesh.verts:
    v.co=pivot+Matrix.Rotation(-.42,3,'Y')@((mount@(transform@v.co-Vector((-.0062,-.0296,.6352))+Vector((0,-.14,0))))-Vector((0,0,.032))-pivot)
bmesh.ops.delete(mesh,geom=[f for f in mesh.faces if f.material_index>3 or f.calc_center_median().z<1.71],context='FACES')
mesh.to_mesh(face.data)
mesh.free()
indices=[p.material_index for p in face.data.polygons]
face.data.materials.clear()
for slot in ['DriverSkin','DriverTeeth','DriverEyeL','DriverEyeR']:
    face.data.materials.append(b.data.materials.new(slot))
for poly,index in zip(face.data.polygons,indices):poly.material_index=index
face.data.update()
pieces.append(face)
b.ops.object.select_all(action='DESELECT')
for o in pieces:o.select_set(True)
b.context.view_layer.objects.active=pieces[0]
b.ops.object.join()
obj=pieces[0]
obj.name='TugHandler'
print('SLOTS',[s.name for s in obj.material_slots])
b.ops.export_scene.fbx(filepath=str(base/'TugHandler.fbx'),use_selection=True,object_types={'MESH'},bake_anim=False,mesh_smooth_type='FACE',axis_forward='-Y',axis_up='Z')
