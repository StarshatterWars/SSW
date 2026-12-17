"""Cut four Deck 7 doorways in the approved corridor kit and install the GROPOS rooms."""
from math import isclose
import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.EditorActorSubsystem)
assets = u.EditorAssetLibrary
world_asset = "/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay"
review_map = "/Game/ThirdPerson/Maps/OrionCentralCoreReview"
suite_maps = ["/Game/Orion/Rooms/OrionDeck07GroposReview",
              "/Game/Orion/Rooms/OrionDeck07GroposStarboardReview"]
openings = [(-72810.0, -72590.0), (-71460.0, -71240.0)]
wall_mesh = "SM_OrionCorridorWall_RecessedStripe"
layout = assets.load_asset(world_asset)
assert not layout.get_editor_property("deck07_gropos_maps"), "Already installed"
assert levels.load_level(review_map)
scene = editor.get_all_level_actors()
stats = {}


def short_parts(t, mesh, category):
    """Return None for a piece outside the cut; otherwise return its retained parts."""
    if t.translation.x < -76000 or t.translation.x > -69000:
        return None
    bb = mesh.get_bounding_box()
    corners = [t.transform_location(u.Vector(x,y,z))
               for x in (bb.min.x,bb.max.x) for y in (bb.min.y,bb.max.y) for z in (bb.min.z,bb.max.z)]
    low = [min(getattr(p,k) for p in corners) for k in "xyz"]
    high = [max(getattr(p,k) for p in corners) for k in "xyz"]
    if low[2]<3775 or high[2]>4150 or not any(low[1]<=y+30 and high[1]>=y-30 for y in (-300,300)):
        return None
    if high[1]-low[1]>85 or high[0]-low[0]<10:
        return None
    intervals=[(low[0],high[0])]
    for left,right in openings:
        cut=[]
        for a,b in intervals:
            if b<=left or a>=right:
                cut.append((a,b))
            else:
                if left-a>.5: cut.append((a,left))
                if b-right>.5: cut.append((right,b))
        intervals=cut
    if intervals==[(low[0],high[0])]:
        return None
    if category=="plaque":
        return []
    q=t.rotation.rotator()
    unit = [t.transform_location(v)-t.translation for v in (u.Vector(1,0,0),u.Vector(0,1,0))]
    axis=0 if abs(unit[0].x)/unit[0].length()>abs(unit[1].x)/unit[1].length() else 1
    assert abs(unit[axis].x)/unit[axis].length()>.999, (category, t)
    local_center=(bb.min+bb.max)*.5
    parts=[]
    for a,b in intervals:
        scale = [t.scale3d.x,t.scale3d.y,t.scale3d.z]
        scale[axis] *= (b-a)/(high[0]-low[0])
        resized=u.Transform(location=t.translation,rotation=q,scale=u.Vector(*scale))
        position=t.translation
        position.x += (a+b)/2-resized.transform_location(local_center).x
        parts.append(u.Transform(location=position,rotation=q,scale=u.Vector(*scale)))
    return parts


def category_for(mesh, t, collision):
    if mesh.get_name()==wall_mesh:
        return "kit"
    if mesh.get_name()!="Cube":
        return None
    p,s=t.translation,t.scale3d
    if abs(abs(p.y)-300)<1 and collision and min(abs(s.y-.16),abs(s.y-.18))<.002:
        if abs(p.z-3967)<1:
            return "collision"
        if abs(p.x+72700)<1 and abs(p.z-4072)<1:
            return "lintel"
    if abs(abs(p.y)-300)<12 and not collision:
        if abs(p.z-3903)<1 and abs(s.z-.08)<.002:
            return "stripe"
        if abs(p.x+72700)<1 and abs(p.z-4045)<1 and abs(s.z-.40)<.002:
            return "plaque"
    return None


def map_instances(mesh, entries, collision):
    edits = {}
    for i,t in enumerate(entries):
        kind=category_for(mesh,t,collision)
        if kind is None:
            continue
        new=short_parts(t,mesh,kind)
        if new is not None:
            edits[i]=new
            stats[kind]=stats.get(kind,0)+1
    return edits


map_edits=[]
for a in scene:
    if not isinstance(a,u.OrionLaunchFloorPanels):
        continue
    c=a.get_editor_property("panels")
    mesh=c.get_editor_property("static_mesh")
    if not mesh:
        continue
    entries=[c.get_instance_transform(i,True) for i in range(c.get_instance_count())]
    new=map_instances(mesh,entries,str(c.get_collision_profile_name())!="NoCollision")
    if new:
        map_edits.append((c,new))
u.log(f"GROPOS_APPROVED_MAP_CUTS {stats}")
map_counts=stats.copy()
stats.clear()
group_edits=[]
groups=list(layout.get_editor_property("mesh_groups"))
for g in groups:
    mesh=g.get_editor_property("mesh")
    if not mesh:
        continue
    entries=list(g.get_editor_property("transforms"))
    new=map_instances(mesh,entries,g.get_editor_property("walk_collision"))
    if new:
        group_edits.append((g,[part for i,t in enumerate(entries) for part in new.get(i,[t])]))
u.log(f"GROPOS_APPROVED_LIVE_CUTS {stats}")
assert stats.get("collision",0)>=4 and stats.get("kit",0)>=4, stats
assert map_counts.get("collision",0)==stats["collision"], (map_counts,stats)

# Replace only the legacy training-door leaves and their standalone room indicators.
def old_door(t):
    p=t.translation
    return abs(p.x+72700)<1 and abs(abs(p.y)-300)<1 and abs(p.z-3905)<1
def old_sign(t):
    p=t.translation
    return abs(p.x+72700)<1 and abs(abs(p.y)-287)<1 and abs(p.z-4045)<1
doors=list(layout.get_editor_property("crew_bulkhead_doors"))
assert sum(map(old_door,doors))==2
old_actors=[a for a in scene if a.get_actor_label() in
            ("D07-P-01 sliding door","D07-S-02 sliding door","D07-P-01 furnishings","D07-S-02 furnishings")
            or (isinstance(a,u.TextRenderActor) and old_sign(a.get_actor_transform()))]
assert len(old_actors)>=4
def old_room(entry):
    p=entry.get_editor_property("transform").translation
    cls=entry.get_editor_property("room_class")
    return cls and "Training" in cls.get_name() and abs(p.x+72700)<1 and abs(p.y)<1500 and abs(p.z-3800)<1
sections=[]
for ref in layout.get_editor_property("interior_sections"):
    cell=ref.get_editor_property("cell")
    if cell.z!=9:
        continue
    suffix="_".join(("N" if n<0 else "P")+str(abs(n)) for n in (cell.x,cell.y,cell.z))
    section=assets.load_asset("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_"+suffix)
    assert section,suffix
    old=list(section.get_editor_property("rooms"))
    kept=[r for r in old if not old_room(r)]
    if len(old)!=len(kept):
        sections.append((section,kept,len(old)-len(kept)))
fixed=list(layout.get_editor_property("officer_quarters"))
fixed_kept=[r for r in fixed if not old_room(r)]
assert sum(count for _,_,count in sections)+len(fixed)-len(fixed_kept)==2
suites=[assets.load_asset(path) for path in suite_maps]
assert all(suites)
layout.set_editor_property("deck07_gropos_maps",suites)

for c, edits in map_edits:
    for i in sorted(edits,reverse=True):
        assert c.remove_instance(i)
        if edits[i]:
            c.add_instances(edits[i],False,True)
for actor in old_actors:
    assert editor.destroy_actor(actor)
for g,entries in group_edits:
    g.set_editor_property("transforms",entries)
layout.set_editor_property("mesh_groups",groups)
layout.set_editor_property("crew_bulkhead_doors",[d for d in doors if not old_door(d)])
layout.set_editor_property("interior_signs",[s for s in layout.get_editor_property("interior_signs")
                                             if not old_sign(s.get_editor_property("transform"))])
layout.set_editor_property("officer_quarters",fixed_kept)
for section, rooms, _ in sections:
    section.set_editor_property("rooms",rooms)
    assert assets.save_loaded_asset(section,False)
assert levels.save_current_level()
assert assets.save_loaded_asset(layout,False)

# Keep the native headers, signs, and fixtures. The live kit supplies the runs between openings.
for path in suite_maps:
    assert levels.load_level(path)
    for a in editor.get_all_level_actors():
        label=a.get_actor_label()
        if label.endswith(" corridor wall") or label=="Course corridor end panel":
            assert editor.destroy_actor(a)
        elif isinstance(a,u.PointLight):
            a.set_editor_property("is_editor_only_actor",False)
    assert levels.save_current_level()
u.log("GROPOS_D07_LIVE_INSTALLED sides=2 openings=4")
