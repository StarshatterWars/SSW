"""Repair Orion stair clearances and standardize interior wayfinding."""
from collections import defaultdict
from math import cos, radians, sin
from pathlib import Path
import re
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from OrionCorridorFinishes import MATTE, apply_wall

FOLDER='Orion interior consistency'
levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
cube=assets.load_asset('/Engine/BasicShapes/Cube')
screen=assets.load_asset('/Game/Models/Orion/LaunchBay/SM_OfficeDesk_Screen_Square')
display=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingLocatorDisplay')
matte=assets.load_asset(MATTE)
assert cube and screen and matte
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path())==FOLDER and actor.get_actor_label().startswith('Matte corridor door'):
        assert actors.destroy_actor(actor)
scene=actors.get_all_level_actors()

def spawn(cls,label,p,yaw):
    actor=actors.spawn_actor_from_class(cls,p,unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor

def mesh_at(label,model,p,size,yaw=0,material=None,collision=False):
    b=model.get_bounds()
    e=b.box_extent
    s=unreal.Vector(*(want/2/max(axis,.01) for want,axis in zip(size,(e.x,e.y,e.z))))
    center=b.origin
    offset=unreal.MathLibrary.rotate_angle_axis(unreal.Vector(center.x*s.x,center.y*s.y,center.z*s.z),
                                               yaw,unreal.Vector(0,0,1))
    actor=spawn(unreal.StaticMeshActor,label,p-offset,yaw)
    actor.set_actor_scale3d(s)
    comp=actor.get_component_by_class(unreal.StaticMeshComponent)
    comp.set_static_mesh(model)
    if material:
        comp.set_material(0,material)
    comp.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    return actor

def box(label,x,y,z,dx,dy,dz):
    return mesh_at(label,cube,unreal.Vector(x,y,z),(dx,dy,dz),material=matte,collision=True)

# These switchbacks use two X lanes. Match each tread and its collision bounds
# to the dividing and outer walls, including the weld-width margin at the edges.
stairs=0
for actor in scene:
    label=actor.get_actor_label()
    if not label.endswith(('Fenris stair tread','stair riser collision')):
        continue
    p,e=actor.get_actor_bounds(False)
    if not 3800<p.z<7200 or not 3390<abs(p.y)<4705:
        continue
    for offset in (0.,-60700.,-32300.):
        if abs(p.x-(63700+offset))<25:
            a,b=63511.+offset,63901.+offset
        elif abs(p.x-(64130+offset))<25:
            a,b=63914.+offset,64309.+offset
        else:
            continue
        scale=actor.get_actor_scale3d()
        desired=b-a
        if abs(e.x*2-desired)>.1:
            scale.x*=desired/(e.x*2)
            actor.set_actor_scale3d(scale)
            center,_=actor.get_actor_bounds(False)
            actor.add_actor_world_offset(unreal.Vector((a+b)/2-center.x,0,0),False,True)
        stairs+=1
        break
assert stairs>1100, stairs

# Gallery doors share the closed leaf's 174 x 210 cm working envelope.
# The original openings are 210 x 250 cm. Fit the visible jambs and collision
# to the actual leaf on both decks without moving its trigger or slide pocket.
frames=0
for actor in scene:
    if not actor.get_actor_label().startswith('Forward windows / ') or not actor.get_actor_label().endswith('doorway head'):
        continue
    p,_=actor.get_actor_bounds(False)
    for sign in (-1,1):
        box('Matte corridor door jamb',p.x+sign*96.5,p.y,p.z-185.,19.,18.5,210.)
    box('Matte corridor door header',p.x,p.y,p.z-60.,210.,18.5,40.2)
    frames+=1
assert frames==20,frames

# Preserve complete room names and berth numbers. Transfer directional labels
# and existing large deck graphics to compact square signs at their anchors.
route=re.compile(r'\b(deck\s*\d|up to|down to|stairs?|switchback|cross passage|cross-ship|'
                 r'forward|aft|port|starboard|personnel lift|you are here)\b|[→←↑↓]',re.I)
groups=defaultdict(list)
for actor in scene:
    if str(actor.get_folder_path())=='Orion deck wayfinding':
        label=actor.get_actor_label().lower()
        if isinstance(actor,unreal.StaticMeshActor) and ('paint panel' in label or 'locator housing' in label or 'locator display' in label):
            assert actors.destroy_actor(actor)
            continue
    if not isinstance(actor,unreal.TextRenderActor) or str(actor.get_folder_path())==FOLDER:
        continue
    text=actor.get_component_by_class(unreal.TextRenderComponent)
    caption=str(text.get_editor_property('text')).strip()
    legacy=str(actor.get_folder_path())=='Orion deck wayfinding'
    if not legacy and (not route.search(caption) or 'berth' in caption.lower() and caption.lower().startswith(('officer berth','crew berth','berth '))):
        continue
    if caption.startswith('[E]') or 'CALL LIFT' in caption.upper():
        continue
    p=actor.get_actor_location()
    yaw=actor.get_actor_rotation().yaw
    key=(round(p.x/8),round(p.y/8),round(p.z/450),round(yaw/5))
    groups[key].append((p,yaw,caption,actor))

def panel(p,yaw,lines):
    forward=unreal.Vector(cos(radians(yaw)),sin(radians(yaw)),0)
    mesh_at('Square wayfinding housing',screen,p,(80,13,80),yaw+90)
    mesh_at('Square wayfinding display',cube,p+forward*8,(.8,67,67),yaw,display or matte)
    for i,line in enumerate(lines):
        z=(len(lines)-1)*8-i*16
        label=spawn(unreal.TextRenderActor,'Square wayfinding text',p+forward*9+unreal.Vector(0,0,z),yaw)
        comp=label.get_component_by_class(unreal.TextRenderComponent)
        comp.set_text(line)
        comp.set_world_size(min(11.,71./max(7,len(line))*.94))
        comp.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        comp.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
        comp.set_text_render_color(unreal.Color(213,241,247,255))

def rows(captions):
    result=[]
    for caption in captions:
        line=''
        for word in caption.replace('·','/').split():
            if len(line)+len(word)>18 and line:
                result.append(line)
                line=''
            line=(line+' '+word).strip()
        if line:
            result.append(line)
    return result[:4]

for entries in groups.values():
    entries.sort(key=lambda entry:entry[0].z,reverse=True)
    p,yaw=entries[0][:2]
    lines=rows([c for _,_,c,_ in entries])
    if lines:
        panel(p,yaw,lines)
    for _,_,_,actor in entries:
        assert actors.destroy_actor(actor)

intervals=0
make_intervals=not any(a.get_actor_label()=='Square wayfinding housing' and str(a.get_folder_path())==FOLDER for a in scene)
for deck,z in (((5,72.),(6,51.),(7,38.)) if make_intervals else ()):
    for side in (-1,1):
        area='PORT' if side<0 else 'STARBOARD'
        for x in (65.,110.,155.,200.,245.,290.,335.,380.,425.,470.,515.,560.,605.):
            panel(unreal.Vector(100*x,side*2980,100*z+162),-side*90,
                  [f'DECK {deck:02d}',area,'PERSONNEL CORRIDOR'])
            intervals+=1
for deck,z in (((8,28.25),(9,18.30)) if make_intervals else ()):
    for side in (-1,1):
        for x in (481.,513.,545.,577.,609.):
            panel(unreal.Vector(100*x,side*17485,100*z+162),side*90,
                  [f'DECK {deck:02d}','PORT' if side<0 else 'STARBOARD','RECREATION'])
            intervals+=1

slots=sum(apply_wall(actor,matte) for actor in actors.get_all_level_actors())
assert levels.save_current_level()
unreal.log(f'ORION_INTERIOR_CONSISTENCY_SAVED stairs={stairs} gallery_frames={frames} panels={len(groups)+intervals} matte_slots={slots}')
