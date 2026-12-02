"""Resolve the remaining stacked ceiling surfaces in the live Orion source map."""
from pathlib import Path
import re
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')

fixed = []
slabs = []
for actor in actors.get_all_level_actors():
    label = actor.get_actor_label().lower()
    if (not isinstance(actor, unreal.StaticMeshActor) or actor.is_hidden_ed()
            or str(actor.get_folder_path()).startswith('Orion forward deck reservations')
            or not re.search(r'ceiling|roof', label) or re.search(r'conduit|fixture|diffuser|lamp|light', label)):
        continue
    rotation = actor.get_actor_rotation()
    mesh = actor.static_mesh_component.static_mesh
    if not mesh or abs(rotation.pitch) > .01 or abs(rotation.roll) > .01:
        continue
    center, extent = actor.get_actor_bounds(False)
    if mesh.get_name() == 'Cube':
        slabs.append((actor,center,extent))
    else:
        fixed.append((center,extent,center.z-extent.z,center.z+extent.z))


def overlap(p,e,q,f):
    return all(min(a+r,b+s)-max(a-r,b-s) > .12
               for a,r,b,s in ((p.x,e.x,q.x,f.x),(p.y,e.y,q.y,f.y)))


changed = 0
for actor,p,e in sorted(slabs,key=lambda item: (-item[2].x*item[2].y,item[0].get_actor_label())):
    neighbors = [(lo,hi) for q,f,lo,hi in fixed if overlap(p,e,q,f)]
    lo,hi = p.z-e.z,p.z+e.z
    bottom,top = lo,hi
    while any(abs(bottom-l)<.6 for l,_ in neighbors):
        bottom += 1.2
    while any(abs(top-h)<.6 for _,h in neighbors):
        top += 1.2
    if bottom != lo or top != hi:
        assert top-bottom > .25, actor.get_actor_label()
        scale = actor.get_actor_scale3d()
        scale.z *= (top-bottom)/(2*e.z)
        actor.set_actor_scale3d(scale)
        point = actor.get_actor_location()
        point.z += (bottom+top)/2-p.z
        actor.set_actor_location(point,False,True)
        changed += 1
    fixed.append((p,e,bottom,top))

assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_LIVE_CEILING_SEAMS cubes={len(slabs)} remounted={changed}')
