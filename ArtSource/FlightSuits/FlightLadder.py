"""Bake a separate flight-suit ladder set without changing original UE animations."""
import bpy as b
from pathlib import Path
qa=Path.cwd()/'Saved/OrionQA'
out=Path.cwd()/'ArtSource/FlightSuits/Rig'
from mathutils import Matrix
import math
def knee(rig,clip,f):
    # Rotate the bend plane around the hip-to-ankle line. Retain ankle orientation and contact point.
    def pulse(t,w):
        return .5+.5*math.cos(min(1,abs(t)/w)*math.pi)
    if 'Down_Enter' in clip or 'Up_Exit' in clip:
        t=f if 'Down_Enter' in clip else 123-f
        angle=-.57*pulse(t-105.5,13)+.14*pulse(t-56,10)
    elif 'Loop' in clip:
        angle=-.14*pulse(f-(11 if 'Up' in clip else 20),7)
    else:angle=0
    if abs(angle)<.00001:return False
    hip=rig.pose.bones['thigh_l'];ankle=rig.pose.bones['foot_l']
    ref=ankle.matrix.copy()
    rot=Matrix.Rotation(angle,4,ankle.head-hip.head)
    M=rot@hip.matrix;M.translation=hip.head;hip.matrix=M
    b.context.view_layer.update()
    ankle.matrix=ref
    b.context.view_layer.update()
    assert (ankle.head-ref.translation).length<.002
    return True

for clip in sorted((qa/'ClimbAudit').glob('MH_OrionLadder_*.fbx')):
    b.ops.wm.read_factory_settings(use_empty=True)
    scene=b.context.scene
    scene.render.fps=30
    b.ops.import_scene.fbx(filepath=str(clip))
    rig=next(o for o in b.context.selected_objects if o.type=='ARMATURE')
    assert len(rig.pose.bones)==341
    action=rig.animation_data.action
    start,end=map(round,action.frame_range)
    for c in list(action.fcurves):
        if not c.data_path.startswith("pose.bones"):action.fcurves.remove(c)
    scene.frame_start=start
    scene.frame_end=end
    scene.unit_settings.scale_length=.01
    rig.matrix_world=Matrix.Identity(4)
    rig.name='root'
    samples=[]
    for f in range(start,end+1):
        scene.frame_set(f)
        knee(rig,clip.stem,f)
        samples.append([rig.pose.bones[n].matrix_basis.to_quaternion() for n in ('thigh_l','foot_l')])
    for c in list(action.fcurves):
        if any(c.data_path.startswith('pose.bones["'+n+'"].rotation') for n in ('thigh_l','foot_l')):
            action.fcurves.remove(c)
    for j,n in enumerate(('thigh_l','foot_l')):
        p=rig.pose.bones[n];p.rotation_mode='QUATERNION'
        for f,sample in enumerate(samples,start):
            if f>start:sample[j].make_compatible(samples[f-start-1][j])
            p.rotation_quaternion=sample[j]
            p.keyframe_insert(data_path='rotation_quaternion',frame=f)
    # Set absolute FBX defaults to the bind pose, outside the exported time range.
    for p in rig.pose.bones:
        p.matrix_basis=Matrix.Identity(4)
        for prop in ('location','rotation_quaternion','scale'):p.keyframe_insert(data_path=prop,frame=start-1)
    scene.frame_set(start-1)
    b.ops.object.select_all(action='DESELECT')
    rig.select_set(True);b.context.view_layer.objects.active=rig
    name=clip.stem.replace('MH_OrionLadder','A_FlightLadder')
    print('DATA',name,start,end,flush=True)
    b.ops.export_scene.fbx(filepath=str(out/(name+'.fbx')),use_selection=True,object_types={'ARMATURE'},add_leaf_bones=False,bake_anim=True,bake_anim_use_all_actions=False,bake_anim_use_nla_strips=False,bake_anim_simplify_factor=0,axis_forward='-Y',axis_up='Z')
