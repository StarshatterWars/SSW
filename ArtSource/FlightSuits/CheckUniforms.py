"""Run in Blender from SSW, using UE animation exports. Units cm."""
import bpy as b, numpy as np, sys, json
from mathutils.bvhtree import BVHTree
from pathlib import Path
qa=Path.cwd()/'Saved/OrionQA'
d=qa/'FlightSuits'
out=Path.cwd()/'ArtSource/FlightSuits/Rig'
def points(m):
    xyz=np.empty(len(m.vertices)*3,'f')
    m.vertices.foreach_get('co',xyz)
    return xyz.reshape(-1,3)
def transform(x,M):
    return x@np.array(M)[:3,:3].T+np.array(M)[:3,3]
def audit(size):
    b.ops.wm.open_mainfile(filepath=str(out/(size+'_Rig.blend')))
    rig=b.data.objects['root']
    parts={k:b.data.objects['SKM_'+(k+'_'+size+'_Flight' if k in ('Alliance','Marakan') else size+'_'+k)] for k in ('Alliance','Marakan','Boots','Gloves','Duty','DutyBoots')}
    for m in parts.values():m.hide_set(False)
    rest={k:points(o.data) for k,o in parts.items()}
    b.context.scene.unit_settings.scale_length=1
    b.ops.import_scene.fbx(filepath=str(out/('SM_'+size+'_PressureHelmet.fbx')),use_anim=False)
    helmet=max([o for o in b.context.selected_objects if o.type=='MESH'],key=lambda o:len(o.data.vertices))
    rest['Helmet']=transform(points(helmet.data),helmet.matrix_world)*100

    parts['Helmet']=helmet
    faces={k:[tuple(p.vertices) for p in o.data.polygons] for k,o in parts.items()}
    print('DATA rest',size,rest['Helmet'].min(0),rest['Helmet'].max(0),flush=True)
    masks={}
    for k in ('Alliance','Marakan','Duty'):
        xyz=rest[k]
        masks[k]=[]
        for j,F in enumerate(faces[k]):
            x,y,z=xyz[list(F)].mean(0)
            if z< (20 if k=='Duty' else 28) or (abs(x)> (37 if size=='Pilot' else 32) and z<118):continue
            masks[k].append(F)
    scene=b.context.scene
    scene.render.fps=30
    clips=sorted(out.glob('A_FlightLadder_*.fbx'))+[out/'A_OrionCockpitSeated.fbx']
    assert len(clips)>=7
    results=[]
    for clip in clips:
        b.ops.import_scene.fbx(filepath=str(clip))
        a=next(o for o in b.context.selected_objects if o.type=='ARMATURE')
        action=a.animation_data.action
        for c in list(action.fcurves):
            if not c.data_path.startswith('pose.bones') or (c.data_path.endswith('.location') and '["pelvis"]' not in c.data_path):
                action.fcurves.remove(c)
        orig=[]
        if 'Ladder' in clip.stem:
            source=qa/'ClimbAudit'/clip.name.replace('A_FlightLadder','MH_OrionLadder')
            b.ops.import_scene.fbx(filepath=str(source))
            ref=next(o for o in b.context.selected_objects if o.type=='ARMATURE').animation_data.action
            for c in list(ref.fcurves):
                if not c.data_path.startswith("pose.bones") or (c.data_path.endswith('.location') and '["pelvis"]' not in c.data_path):
                    ref.fcurves.remove(c)
            rig.animation_data_create().action=ref
            joints=['foot_l','foot_r','hand_l','hand_r']
            for f in range(round(ref.frame_range[0]),round(ref.frame_range[1])+1):
                scene.frame_set(f)
                orig.append(np.array([rig.pose.bones[j].head for j in joints]))
        rig.animation_data_create().action=action
        start,end=map(round,action.frame_range)
        print('DATA clip',clip.stem,start,end,flush=True)
        assert not orig or len(orig)==end-start+1
        for f in range(start,end+1):
            scene.frame_set(f)
            if orig:
                delta=abs(orig[f-start]-np.array([rig.pose.bones[j].head for j in joints])).max()
                assert delta<.50,(clip.stem,f,delta)
            dg=b.context.evaluated_depsgraph_get()
            xyz={k:points(m.evaluated_get(dg).data) for k,m in parts.items() if k!='Helmet'}
            xyz['Helmet']=transform(rest['Helmet'],rig.pose.bones['head'].matrix@rig.data.bones['head'].matrix_local.inverted())
            assert all(np.isfinite(v).all() and np.abs(v).max()<500 for v in xyz.values())
            trees={k:BVHTree.FromPolygons(v.tolist(),masks.get(k,faces[k])) for k,v in xyz.items()}
            counts={}
            for k in masks:
                for p in ('Helmet','Gloves','DutyBoots' if k=='Duty' else 'Boots'):
                    hits=trees[k].overlap(trees[p])
                    counts[k+p]=len(hits)
                    if hits and k=='Alliance':
                        pts=np.array([rest[k][masks[k][i][0]] for i,j in hits])
                        print('AREA',size,clip.stem,f,p,pts.min(0).round(1),pts.max(0).round(1),flush=True)
            results.append([clip.stem,f,counts])
            if f==21:np.savez(qa/(size+clip.stem+"21.npz"),**xyz)
            if f==(start+end)//2 or f==round((start+end)/2):
                np.savez(qa/(size+clip.stem+'.npz'),**xyz)
        print('DATA hits',max(r[2]['AllianceHelmet'] for r in results[-(end-start+1):]),max(r[2]['AllianceGloves'] for r in results[-(end-start+1):]),max(r[2]['AllianceBoots'] for r in results[-(end-start+1):]),flush=True)
    for clip,f,c in results:
        for faction in ('Alliance','Marakan'):
            assert all(c[faction+part]==0 for part in ('Helmet','Gloves','Boots')),(size,clip,f,c)
    (qa/(size+'Verified.json')).write_text(json.dumps(results,indent=2))
    np.savez(qa/(size+'Rest.npz'),**rest)
    (qa/(size+'Faces.json')).write_text(json.dumps(faces))
for size in sys.argv[sys.argv.index('--')+1:] or ['Pilot','Zuri']:audit(size)
