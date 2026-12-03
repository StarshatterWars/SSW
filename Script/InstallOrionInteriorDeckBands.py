"""Fit collision-free deck bands to the visible Orion interior shell."""
from pathlib import Path
import re
import sys
import unreal

root=Path(unreal.Paths.project_dir())
sys.path.insert(0,str(root/'Script'))
from ExportOrionLaunchLayout import export_layout
from OrionDeckPalette import COLOR_NAMES

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene=actors.get_all_level_actors()
folder='Orion deck wall bands'
for actor in scene:
    if str(actor.get_folder_path())==folder and actor.actor_has_tag(unreal.Name('OrionDeckBand')):
        assert actors.destroy_actor(actor)
scene=actors.get_all_level_actors()
cube=assets.load_asset('/Engine/BasicShapes/Cube')
colors=[assets.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBand'+name) for name in COLOR_NAMES]
assert cube and all(colors)
# Include the in-service intermediate accommodation floors between Decks 10 and 11.
# The flight floor shares the Deck 11/12 band even where it is currently numbered 13.
decks=[
    (20450,1),(19700,2),(17360,1),(16560,2),(14410,3),(10900,4),
    (7200,5),(5100,6),(3800,7),(2825,8),(1830,9),(185.8252861,10),
    (-234.1747139,11),(-654.1747139,11),(-2034.1747139,12),(-4300,13),(-5500,14),
]
by_deck={deck:colors[(deck-1)//2] for deck in range(1,15)}
excluded=re.compile(r'guard|jamb|header|ceiling|glass|window|picture|rib|stair|lift|door|envelope|hull|collider|blocker')
wall=re.compile(r'wall|bulkhead|partition')
existing=[]
for a in scene:
    for mesh in a.get_components_by_class(unreal.StaticMeshComponent):
        material=mesh.get_material(0)
        if material in colors and mesh.is_visible() and not a.get_editor_property('hidden'):
            p,e=a.get_actor_bounds(False)
            existing.append(((p.x,p.y,p.z),(e.x,e.y,e.z)))
groups={}
def band(label, p, size, material):
    moving='transfer door' in label
    key=(material.get_name(),moving)
    data=groups.setdefault(key,(material,[]))
    data[1].append(unreal.Transform(location=unreal.Vector(*p),
                                  scale=unreal.Vector(*(v/100 for v in size))))
seen=set()
count=0
doors=0
for a in scene:
    label=a.get_actor_label().lower()
    if a.get_editor_property('hidden') or str(a.get_folder_path()).startswith('Orion forward deck reservations'):
        continue
    if isinstance(a,unreal.PersonnelSlidingDoor):
        n=min(decks,key=lambda d:abs(d[0]+105-a.get_actor_location().z))[1]
        a.set_editor_property('deck_stripe_material',by_deck[n])
        doors+=1
        continue
    if not isinstance(a,unreal.StaticMeshActor):
        continue
    flight_door='recovery style transfer door ' in label and 'collision' not in label
    if not flight_door and (not wall.search(label) or excluded.search(label)):
        continue
    mesh=a.static_mesh_component.static_mesh
    if not mesh or not a.static_mesh_component.is_visible():
        continue
    r=a.get_actor_rotation()
    if abs(r.pitch)>.5 or abs(r.roll)>.5 or abs(r.yaw-round(r.yaw/90)*90)>.5:
        continue
    c,e=a.get_actor_bounds(False)
    p=(c.x,c.y)
    half=(e.x,e.y)
    along=0 if e.x>e.y else 1
    normal=1-along
    if not (half[along]>=45 and half[normal]<=150 and e.z>=85):
        continue
    floor,deck=min(decks,key=lambda d:abs(d[0]-(c.z-e.z)))
    if not flight_door and abs(c.z-e.z-floor)>45:
        continue
    z=floor+102
    if not c.z-e.z+12<z<c.z+e.z-12:
        continue
    for side in (-1,1):
        face=p[normal]+side*(half[normal]+.39)
        lo,hi=p[along]-half[along]+.05,p[along]+half[along]-.05
        key=(deck,normal,round(face,1),round(lo,1),round(hi,1))
        if key in seen:
            continue
        seen.add(key)
        if not flight_door and any(abs(pos[normal]-face) < ext[normal]+2
                                  and abs(pos[2]-z)<10
                                  and pos[along]-ext[along] <=lo+2 and pos[along]+ext[along]>=hi-2
                                  for pos,ext in existing):
            continue
        center=[0.,0.,z]
        center[along]=(lo+hi)/2
        center[normal]=face
        dim=[.5,.5,8.]
        dim[along]=hi-lo
        marker=f'Deck {deck} wall band'
        if flight_door:
            marker=f'Deck {deck} recovery style transfer door band'
        band(marker,center,dim,by_deck[deck])
        count+=1
assert count and doors
for (name,moving),(material,transforms) in groups.items():
    layer=actors.spawn_actor_from_class(unreal.OrionLaunchFloorPanels,unreal.Vector())
    layer.set_actor_label(f'{name} {"transfer door" if moving else "wall"} bands')
    layer.set_folder_path(unreal.Name(folder))
    tags=[unreal.Name('OrionDeckBand')]
    if moving:
        tags.append(unreal.Name('OrionTransferDoorBand'))
    layer.set_editor_property('tags',tags)
    component=layer.get_editor_property('panels')
    component.set_static_mesh(cube)
    component.set_material(0,material)
    component.set_cast_shadow(False)
    component.add_instances(transforms,False)
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_INTERIOR_DECK_BANDS_BAKED bands={count} sliding_doors={doors}')
unreal.SystemLibrary.quit_editor()


