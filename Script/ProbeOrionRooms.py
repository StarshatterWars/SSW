"""Non-saving inspection of the core review world, with current runtime furnishings."""
import unreal as u,json,math,traceback
from pathlib import Path
root=Path(u.Paths.project_dir()).resolve()
out=root/'Saved/OrionWalk'
out.mkdir(exist_ok=True)
assert u.get_editor_subsystem(u.LevelEditorSubsystem).load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')

world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
V=u.Vector
actors=u.get_editor_subsystem(u.EditorActorSubsystem)
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
# Restore the baked walk supports and walls omitted by the editor display actors.
for group in layout.get_editor_property('mesh_groups'):
 if not group.get_editor_property('walk_collision'):continue
 mesh=group.get_editor_property('mesh')
 if not mesh:continue
 name=mesh.get_name()
 hidden=group.get_editor_property('hidden')
 if not hidden and name!='Cube' and 'slab' not in name.lower():continue
 transforms=group.get_editor_property('transforms')
 if not transforms:continue
 a=actors.spawn_actor_from_class(u.OrionLaunchFloorPanels,V(),u.Rotator(),transient=True)
 a.set_actor_label(('Walk support ' if hidden else 'Baked ')+name)
 c=a.get_editor_property('panels')
 c.set_static_mesh(mesh)
 c.set_collision_profile_name('BlockAll')
 c.set_collision_enabled(u.CollisionEnabled.QUERY_ONLY)
 c.add_instances(list(transforms),False,True,False)
 u.log('BakedWalk '+name+' '+str(hidden)+' '+str(len(transforms)))
def cast(a,b,pawn=False):
 if pawn:
  h=u.SystemLibrary.capsule_trace_single_by_profile(world,a,b,34.,84.,'Pawn',False,[],u.DrawDebugTrace.NONE,True)
 else:h=u.SystemLibrary.line_trace_single(world,a,b,u.TraceTypeQuery.TRACE_TYPE_QUERY1,True,[],u.DrawDebugTrace.NONE,True)
 if not h:return None
 t=h.to_tuple()
 return [t[9].get_actor_label() if hasattr(t[9],'get_actor_label') else str(t[9]),round(t[3],1)]
rows=json.loads((out/'shots.json').read_text())
checks=[]
for j in range(0,len(rows),3):
 d,key,k,x,y,z,*_=rows[j]
 end=rows[j+2]
 start=V(x,y,z)
 delta=V(end[3]-x,end[4]-y,0)
 for step in range(9):
  v=start+delta*(step/8.)
  floor=cast(v+V(0,0,70),v-V(0,0,300))
  capsule=cast(v+V(0,0,107),v-V(0,0,15),True)
  blocked=cast(v+V(0,0,95),v+V(0,0,95)+delta/8.,True)
  sight=[]
  if step==4:
   eye=v+V(0,0,150)
   for a in range(0,360,30):
    r=math.radians(a)
    hit=cast(eye,eye+V(math.cos(r),math.sin(r),0)*10000)
    sight.append(hit[1] if hit else 10000)
  checks.append([d,key,step,floor,capsule,blocked,sight])
(out/'bakedchecks.json').write_text(json.dumps(checks))
u.log('WalkChecked '+str(len(checks)))
