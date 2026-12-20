"""Bake the existing seated pose into a single non-ticking handler in TugFrame space."""
import bpy as b
from pathlib import Path
from mathutils import Matrix,Vector
from math import pi
base=Path(__file__).resolve().parent
b.ops.wm.read_factory_settings(use_empty=True)
def read(name):
    b.ops.import_scene.fbx(filepath=str(base.parent/'FlightSuits'/'Rig'/(name+'.fbx')))
    return next(o for o in b.context.selected_objects if o.type==('ARMATURE' if name.startswith('A_') else 'MESH'))
rig=read('A_OrionCockpitSeated')
b.context.scene.frame_set(2)
pieces=[]
for name in ['SKM_Alliance_Pilot_Flight','SKM_Pilot_Boots','SKM_Pilot_Gloves','SM_Pilot_PressureHelmet']:
    o=read(name)
    if name.startswith('SKM'):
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
            if 'Gloves' in name:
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
b.ops.object.select_all(action='DESELECT')
for o in pieces:o.select_set(True)
b.context.view_layer.objects.active=pieces[0]
b.ops.object.join()
obj=pieces[0]
obj.name='TugHandler'
print('SLOTS',[s.name for s in obj.material_slots])
b.ops.export_scene.fbx(filepath=str(base/'TugHandler.fbx'),use_selection=True,object_types={'MESH'},bake_anim=False,mesh_smooth_type='FACE',axis_forward='-Y',axis_up='Z')
