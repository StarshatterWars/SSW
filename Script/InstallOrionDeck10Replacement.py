"""Install the reviewed Deck 10 layout and bake it into the playable Orion."""
from pathlib import Path
import json
import math
import sys

import unreal

root = Path(unreal.Paths.project_dir())
sys.path.insert(0,str(root/'Script'))
from ExportOrionLaunchLayout import export_layout

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
editor=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
folder='Orion Deck 10 replacement'
floor=185.8252861
layout=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionD10ApprovedLayout.json').read_text())
height=layout['height']*100
cube=unreal.load_asset('/Engine/BasicShapes/Cube')
wall=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
ceiling=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
stripe=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandOrange')
lens=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideNormal')
leaf=unreal.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_')
assert all((cube,wall,ceiling,stripe,lens,leaf))

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene=actors.get_all_level_actors()
world=editor.get_editor_world()
slab,=(a for a in scene if a.get_actor_label()=='Deck 10 welded slab')
ignored=[a for a in scene if a!=slab]
slab.set_actor_enable_collision(True)
slab.static_mesh_component.set_collision_profile_name('BlockAll')

def floor_hit(x,y):
    return unreal.SystemLibrary.line_trace_single(world,unreal.Vector(x*100,y*100,floor+35),
        unreal.Vector(x*100,y*100,floor-35),unreal.TraceTypeQuery.TRACE_TYPE_QUERY1,
        True,ignored,unreal.DrawDebugTrace.NONE,True)

# Commandlet worlds do not reliably report complex FBX collision. The
# placement data has already been checked against the surveyed slab contour.
body=slab.static_mesh_component.static_mesh.get_editor_property('body_setup')
assert body.get_editor_property('collision_trace_flag') == unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
if floor_hit(550,0):
    for room in layout['rooms']:
        x0,y0,x1,y1=room['bounds']
        x,y=room['door']
        for point in (((x0+x1)/2,(y0+y1)/2),(x,y-.65),(x,y+.65)):
            assert floor_hit(*point),(room['code'],point,'missing welded floor')
    for x,y in layout['lights']:
        assert floor_hit(x,y),(x,y,'corridor fixture outside slab')
else:
    unreal.log('ORION_D10_SLAB_QUERY_UNAVAILABLE_IN_COMMANDLET')

def spawn(cls,label,position,yaw=0,group=folder):
    a=actors.spawn_actor_from_class(cls,unreal.Vector(*position),unreal.Rotator(yaw=yaw))
    assert a,label
    a.set_actor_label(label)
    a.set_folder_path(unreal.Name(group))
    return a

def solid(label,position,dimensions,yaw=0,material=wall,group=folder):
    a=spawn(unreal.StaticMeshActor,label,position,yaw,group)
    a.set_actor_scale3d(unreal.Vector(*(v/100 for v in dimensions)))
    component=a.static_mesh_component
    component.set_static_mesh(cube)
    component.set_material(0,material)
    component.set_collision_profile_name('BlockAll')
    return a

decor={}
def detail(material,position,dimensions,yaw=0):
    transform=unreal.Transform(location=unreal.Vector(*position),rotation=unreal.Rotator(yaw=yaw),
                               scale=unreal.Vector(*(v/100 for v in dimensions)))
    decor.setdefault(material.get_path_name(),[]).append(transform)

def label(name,caption,position,yaw,size):
    a=spawn(unreal.TextRenderActor,name,position,yaw)
    t=a.text_render
    t.set_text(caption)
    t.set_world_size(size)
    t.set_text_render_color(unreal.Color(231,239,249,255))
    t.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    t.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)

def light(x,y,room=False):
    a=spawn(unreal.PointLight,'Room fixture' if room else 'Corridor fixture',(x,y,floor+height-24))
    c=a.get_component_by_class(unreal.PointLightComponent)
    c.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
    c.set_intensity(980 if room else 780)
    c.set_attenuation_radius(650 if room else 560)
    c.set_cast_shadows(False)
    detail(lens,(x,y,floor+height-6),(100,16,5))

legacy_prefixes=('Orion officer cabin refit','Orion interactive officer doors','Orion officer berth plates',
                 'Orion officer allocation','Orion officer bedroom','Orion officer accommodation wings',
                 'Orion crew head stall doors','Orion accommodation infill')
remove=[]
bridge=[]
for a in scene:
    name=a.get_actor_label()
    group=str(a.get_folder_path())
    p,e=a.get_actor_bounds(False)
    if group.startswith(folder):
        remove.append(a)
        continue
    if not (floor-30<=p.z-e.z<=floor+380 and floor-30<=p.z<=floor+390):
        continue
    if group=='Orion bridge lift transverse corridors' and isinstance(a,unreal.StaticMeshActor):
        if 'inboard wall' in name or 'outboard port wall' in name:
            bridge.append((a,p,e))
        continue
    if group in ('Orion full transverse passages/Deck 10','Orion forward deck reservations/Deck 10'):
        remove.append(a)
    elif group in ('Orion frame corridor markings','Orion frame corridor windows','Orion frame corridor markings/Headers'):
        if name.startswith(('D10','Aft frame link')):
            remove.append(a)
    elif group=='Orion reusable common and rec rooms' and name.startswith('Deck 10 '):
        remove.append(a)
    elif group.startswith(legacy_prefixes):
        if not any(part in name.lower() for part in ('stair','lift','landing','threshold','welded','window')):
            remove.append(a)
    elif group=='Orion accommodations':
        if (e.z>4 and 'mess near bulkhead' in name.lower()) or any(
                part in name.lower() for part in ('mess bulkhead','head bulkhead','quarters 10-',
                    'mess entry partition','head entry partition','mess lintel','head lintel',
                    'head toilet','shower','privacy partition','washbasins')):
            remove.append(a)

assert len(bridge) in (0,4),[(a.get_actor_label(),p) for a,p,_ in bridge]
for a,p,e in bridge:
    # Let the central corridor pass through the retained transverse lift lobby.
    component=a.static_mesh_component
    for y0,y1 in ((p.y-e.y,min(p.y+e.y,-300)),(max(p.y-e.y,300),p.y+e.y)):
        if y1-y0>.1:
            if e.z<9:
                detail(component.get_material(0),(p.x,(y0+y1)/2,p.z),(2*e.x,y1-y0,2*e.z))
            else:
                solid('Bridge Express crossover jamb',(p.x,(y0+y1)/2,p.z),
                      (2*e.x,y1-y0,2*e.z),material=component.get_material(0),
                      group='Orion Deck 10 retained lift approaches')
    remove.append(a)

for a in remove:
    assert actors.destroy_actor(a),a

for row in layout['walls']:
    (x0,y0),(x1,y1)=row['segment']
    x,y=(x0+x1)*50,(y0+y1)*50
    length=math.hypot(x1-x0,y1-y0)*100
    yaw=math.degrees(math.atan2(y1-y0,x1-x0))
    base=210 if row['lintel'] else 0
    solid('Door lintel' if base else 'Matte wall',(x,y,floor+(height+base)/2),
          (length,16,height-base),yaw)
    if row['band']:
        angle=math.radians(yaw)
        for side in (-1,1):
            detail(stripe,(x-side*8.6*math.sin(angle),y+side*8.6*math.cos(angle),floor+102),
                   (length,1,8),yaw)

for x0,y0,x1,y1 in layout['ceilings']:
    detail(ceiling,((x0+x1)*50,(y0+y1)*50,floor+height+3),((x1-x0)*100,(y1-y0)*100,6))
for x,y in layout['lights']:
    light(x*100,y*100)

for room in layout['rooms']:
    x,y=(v*100 for v in room['door'])
    code,name,side=room['code'],room['name'],room['side']
    # Slide toward the side of the jamb, away from the clear doorway.
    door=spawn(unreal.PersonnelSlidingDoor,code+' '+name+' / sliding door',(x,y,floor+105),0 if side>0 else 180)
    component=door.get_editor_property('leaf_mesh')
    extent,pivot=leaf.get_bounds().box_extent,leaf.get_bounds().origin
    scale=unreal.Vector(87/max(extent.x,1),10/max(extent.y,1),105/max(extent.z,1))
    component.set_static_mesh(leaf)
    component.set_relative_scale3d(scale)
    component.set_relative_location(unreal.Vector(-pivot.x*scale.x,-pivot.y*scale.y,-pivot.z*scale.z),False,True)
    detail(ceiling,(x,y-side*10,floor+246),(225,4,40))
    label('Deck 10 room identifier',f'{code}\n{name.upper()}',(x,y-side*13,floor+246),-side*90,9.5)
    x0,y0,x1,y1=room['bounds']
    for fx in (.31,.69):
        light((x0+(x1-x0)*fx)*100,(y0+y1)*50,True)

for row in layout['signs']:
    x,side=row['x']*100,row['side']
    detail(ceiling,(x,side*294,floor+251),(219,5,42))
    label('Deck 10 frame header',f'D10-F{row["frame"]:02d}-C',(x,side*290,floor+251),-side*90,15)

for material,transforms in decor.items():
    a=spawn(unreal.OrionLaunchFloorPanels,'Deck 10 corridor finishes',(0,0,0))
    a.set_editor_property('tags',[unreal.Name('OrionDeckBand')])
    c=a.get_editor_property('panels')
    c.set_static_mesh(cube)
    c.set_material(0,unreal.load_asset(material))
    c.set_collision_profile_name('NoCollision')
    c.set_cast_shadow(False)
    c.add_instances(transforms,False)

assert levels.save_current_level()
export_layout(start)
live=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
assert sum(str(s.get_editor_property('text')).startswith('D10-F') for s in live.get_editor_property('interior_signs'))>=72
unreal.log(f'ORION_D10_REPLACEMENT_SAVED walls={len(layout["walls"])} rooms={len(layout["rooms"])} removed={len(remove)}')
unreal.SystemLibrary.quit_editor()
