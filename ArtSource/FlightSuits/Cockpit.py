"""Generate the independent pilot seated loop from an Orion switch pose."""
import bpy as b,math
from mathutils import Vector,Matrix
from pathlib import Path
b.ops.wm.read_factory_settings(use_empty=True)
d=Path.cwd()/'Saved/OrionQA/FlightSuits'
out=Path.cwd()/'ArtSource/FlightSuits/Rig'
scene=b.context.scene
scene.render.fps=30
b.ops.import_scene.fbx(filepath=str(d/'MH_MM_Orion_PilotFlipsSwitches.fbx'))
a=next(o for o in b.context.selected_objects if o.type=='ARMATURE')
scene.frame_set(76)
print('DATA',a.name,len(a.pose.bones),a.matrix_world)
for name in ('pelvis','thigh_l','calf_l','foot_l','head','upperarm_l','lowerarm_l','hand_l','upperarm_r','lowerarm_r','hand_r'):
    print('DATA',name,list(a.pose.bones[name].head))
pose={p.name:p.matrix_basis.copy() for p in a.pose.bones}
a.animation_data_clear()
a.name='root'
a.matrix_world=Matrix.Identity(4)
scene.unit_settings.scale_length=.01
scene.frame_start=1;scene.frame_end=121
for p in a.pose.bones:
    p.rotation_mode='QUATERNION'
    p.matrix_basis=pose[p.name]
    if any(p.name.startswith(s) for s in ['index','pinky','middle','ring','thumb']):p.rotation_quaternion.identity()
    if p.name!='pelvis':p.location=(0,0,0)
    for prop in ('location','rotation_quaternion','scale'):p.keyframe_insert(data_path=prop,frame=1)
scene.frame_set(1)
def aim(n,child,direction):
    p=a.pose.bones[n]
    v=a.pose.bones[child].head-p.head
    m=p.matrix.copy()
    pos=m.translation.copy()
    m=v.rotation_difference(Vector(direction)).to_matrix().to_4x4()@m
    m.translation=pos;p.matrix=m
    p.keyframe_insert(data_path='rotation_quaternion',frame=1)
    b.context.view_layer.update()
for n,c in zip(['spine_01','spine_02','spine_03','spine_04','spine_05','neck_01','neck_02'],['spine_02','spine_03','spine_04','spine_05','neck_01','neck_02','head']):
    aim(n,c,(0,-.19 if n.startswith('neck') else .045,1))
for suffix,s in [('_l',1),('_r',-1)]:
    aim('calf'+suffix,'foot'+suffix,(0,-.22,-1))
    aim('foot'+suffix,'ball'+suffix,(.10*s,-1,-.35))
    aim('upperarm'+suffix,'lowerarm'+suffix,(.22*s,-.55,-.85))
    aim('lowerarm'+suffix,'hand'+suffix,(-.19*s,-1,.27))
    aim('hand'+suffix,'middle_01'+suffix,(-.15*s,-1,.12))
base={p.name:p.matrix_basis.copy() for p in a.pose.bones}
for t in range(1,122,4):
    phase=(t-1)*math.pi/60
    for n,axis,angle in [('spine_03','Y',.016*math.sin(phase)),('head','X',.053+.042*math.sin(phase)),('neck_01','Y',.019*math.sin(phase*2))]:
        p=a.pose.bones[n]
        p.matrix_basis=base[n]@Matrix.Rotation(angle,4,axis)
        p.keyframe_insert(data_path='rotation_quaternion',frame=t)
b.ops.object.select_all(action='DESELECT')
a.select_set(True)
b.context.view_layer.objects.active=a
for p in a.pose.bones:
    p.matrix_basis=Matrix.Identity(4)
    for prop in ('location','rotation_quaternion','scale'):p.keyframe_insert(data_path=prop,frame=0)
scene.frame_set(0)
b.ops.export_scene.fbx(filepath=str(out/'A_OrionCockpitSeated.fbx'),use_selection=True,object_types={'ARMATURE'},add_leaf_bones=False,bake_anim=True,bake_anim_use_all_actions=False,bake_anim_use_nla_strips=False,bake_anim_simplify_factor=0,axis_forward='-Y',axis_up='Z')
