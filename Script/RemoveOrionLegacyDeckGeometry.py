"""Clear retired geometry and covered underlays from the welded Orion decks."""
from pathlib import Path
import re
import sys
import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Script'))
from ExportOrionLaunchLayout import export_layout

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
editor=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
world=editor.get_editor_world()
scene=actors.get_all_level_actors()
heights={5:7200,6:5100,7:3800,8:2825,9:1830,10:185.8252861,11:-234.1747139}
slabs={int(a.get_actor_label().split()[1]):a for a in scene if a.get_actor_label().endswith(' welded slab')}
assert all(n in slabs for n in heights)
only_slabs=[a for a in scene if a not in slabs.values()]
floor_label=re.compile(r'floor|deck$|walking surface|^side corridor connector$|^infill deck wing$')
protected=re.compile(r'stair|lift|hull|threshold|landing|freight|recreation|rec gallery|transfer|runway|window|fighter|flight bay|catwalk|welded')
legacy_berth=re.compile(r'^Orion enlisted berthing/Deck (05|06|07)/(Port|Starboard)/Berth ')
room_prefixes=('Orion officer accommodation wings/Deck 10/',
               'Orion officer accommodation wings/Furnishings/Deck 10 /',
               'Orion officer bedrooms/OFFICERS QUARTERS 10-')
removed=[]
for a in scene:
    f=str(a.get_folder_path())
    n=a.get_actor_label()
    p,e=a.get_actor_bounds(False)
    if not heights[11]-45 < p.z < heights[5]+390:
        continue
    if f.startswith(room_prefixes) or legacy_berth.search(f):
        if not protected.search(n.lower()):
            removed.append(a)
        continue
    if not isinstance(a,unreal.StaticMeshActor):
        continue
    if a.get_editor_property('hidden') and not a.get_actor_enable_collision():
        removed.append(a)
        continue
    if (protected.search(n.lower()) or not floor_label.search(n.lower())
            or e.z>28 or min(e.x,e.y)<15 or f.startswith('Orion forward deck reservations')):
        continue
    z=p.z+e.z
    deck=min(heights,key=lambda k:abs(heights[k]-z))
    if abs(heights[deck]-z)>1.5:
        continue
    q=a.get_actor_rotation()
    if any(abs(v-round(v/90)*90)>.01 for v in (q.pitch,q.yaw,q.roll)):
        continue
    height=heights[deck]
    # Take bounded samples, including the perimeter and center. Large supports
    # are left in place unless an exact slab coverage check can prove redundancy.
    if max(e.x,e.y)>650:
        continue
    xs=[p.x+e.x*k for k in (-.99,-.66,-.33,0,.33,.66,.99)]
    ys=[p.y+e.y*k for k in (-.99,-.66,-.33,0,.33,.66,.99)]
    def has_slab(x,y):
        hit=unreal.SystemLibrary.line_trace_single(
            world,unreal.Vector(x,y,height+3),unreal.Vector(x,y,height-3),
            unreal.TraceTypeQuery.TRACE_TYPE_QUERY1,True,only_slabs,unreal.DrawDebugTrace.NONE,True)
        return hit is not None
    if all(has_slab(x,y) for x in xs for y in ys):
        removed.append(a)
assert removed
for a in removed:
    unreal.log(f'ORION_RETIRED_DECK_GEOMETRY {a.get_folder_path()} / {a.get_actor_label()}')
assert actors.destroy_actors(removed)
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_LEGACY_DECK_GEOMETRY_REMOVED {len(removed)}')
unreal.SystemLibrary.quit_editor()
