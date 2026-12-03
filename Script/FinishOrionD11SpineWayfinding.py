"""Finish Deck 11 circulation, deck markings and access signage."""
from pathlib import Path
import re
import sys
import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Script'))
from ExportOrionLaunchLayout import export_layout

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene=actors.get_all_level_actors()
folder='Orion Deck 11 corridor finishes'
sign_folder=folder+'/Frame headers'
assert not any(str(a.get_folder_path()).startswith(folder) for a in scene)
z=-234.1747139
cube=unreal.load_asset('/Engine/BasicShapes/Cube')
wall=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
red=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandRed')
tile=unreal.load_asset('/Game/Models/Orion/Decks/M_OrionGrayFloor_1m')
trim=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
icon=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideNormal')
assert all((cube,wall,red,tile,trim,icon))

def spawn(cls,label,position,group=folder,yaw=0):
    a=actors.spawn_actor_from_class(cls,unreal.Vector(*position),unreal.Rotator(yaw=yaw))
    a.set_actor_label(label)
    a.set_folder_path(unreal.Name(group))
    return a

def block(label,x0,x1,y0,y1,z0,z1,material,walk=False,group=folder):
    assert x1>x0 and y1>y0 and z1>z0,label
    a=spawn(unreal.StaticMeshActor,label,((x0+x1)/2,(y0+y1)/2,(z0+z1)/2),group)
    a.set_actor_scale3d(unreal.Vector((x1-x0)/100,(y1-y0)/100,(z1-z0)/100))
    c=a.static_mesh_component
    c.set_static_mesh(cube)
    c.set_material(0,material)
    c.set_collision_profile_name('BlockAll' if walk else 'NoCollision')
    return a

def along_x(label,x0,x1,y,z0,z1,material,width=8,walk=False):
    return block(label,x0,x1,y-width/2,y+width/2,z0,z1,material,walk)

def along_y(label,x,y0,y1,z0,z1,material,width=8,walk=False):
    return block(label,x-width/2,x+width/2,y0,y1,z0,z1,material,walk)

def light(x,y):
    a=spawn(unreal.PointLight,'Aft return ceiling light',(x,y,z+292))
    c=a.get_component_by_class(unreal.PointLightComponent)
    c.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
    c.set_intensity(1050)
    c.set_attenuation_radius(870)
    c.set_cast_shadows(False)

# Move the floating center-frame plaques to the walls. The side portal plaques
# stay on their frames, flush to the face of the bulkhead.
headers={}
for a in scene:
    name=a.get_actor_label()
    group=str(a.get_folder_path())
    if group=='Orion Deck 11 finished spine':
        matched=re.fullmatch(r'D11-F(\d\d)-C',name)
        if matched:
            x=a.get_actor_location().x
            headers.setdefault(int(matched.group(1)),[]).append(x)
            assert actors.destroy_actor(a)
        elif name=='Center frame sign housing':
            assert actors.destroy_actor(a)
    elif name=='Straight entrance header' and group=='Orion Deck 11 straight entrance':
        # A full-width non-structural remnant under the new continuous deckhead.
        assert actors.destroy_actor(a)
    elif name=='Launch bulkhead /  upper deck' or (
            name=='Retained outboard structure' and group=='Orion Deck 11 straight entrance'
            and abs(a.get_actor_bounds(False)[0].z+a.get_actor_bounds(False)[1].z-z)<1):
        a.static_mesh_component.set_material(0,tile)

# Use the welded slab for the return routes. Pull open the two side walls at
# the aft end and connect each side back to its Frame 10 passage.
for a in actors.get_all_level_actors():
    name=a.get_actor_label()
    if str(a.get_folder_path())!='Orion live Deck 11 crossovers':
        continue
    c,e=a.get_actor_bounds(False)
    if name in ('Matte corridor wall','Deck color band') and abs(c.x-e.x+73700)<1:
        x0,x1=-73100,c.x+e.x
        material=a.static_mesh_component.get_material(0)
        block(name,x0,x1,c.y-e.y,c.y+e.y,c.z-e.z,c.z+e.z,material,name!='Deck color band')
        assert actors.destroy_actor(a)
    elif name=='Side corridor end wall' and abs(c.x+66000)<1 and abs(abs(c.y)-2100)<1:
        assert actors.destroy_actor(a)

for side in (-1,1):
    inner,outer=sorted((side*300,side*2400))
    branch0,branch1=sorted((side*300,side*1800))
    along_y('Aft return outer bulkhead',-73708,inner,outer,z,z+350,wall,16,True)
    along_y('Aft return inner bulkhead',-73092,branch0,branch1,z,z+350,wall,16,True)
    along_x('Aft return outboard wall',-73700,-66000,side*2408,z,z+350,wall,16,True)
    along_x('Aft return inboard wall',-73100,-66000,side*1792,z,z+350,wall,16,True)
    along_y('Aft return bulkhead stripe',-73699,inner,outer,z+98,z+106,red,1)
    along_y('Aft return bulkhead stripe',-73101,branch0,branch1,z+98,z+106,red,1)
    along_x('Aft return deck stripe',-73700,-66000,side*2399,z+98,z+106,red,1)
    along_x('Aft return deck stripe',-73100,-66000,side*1801,z+98,z+106,red,1)
    block('Aft return deckhead',-73700,-73100,inner,outer,z+350,z+366,trim)
    y0,y1=sorted((side*1800,side*2400))
    block('Aft return deckhead',-73100,-66000,y0,y1,z+350,z+366,trim)
    for x in range(-73400,-66000,750):
        light(x,side*2100)
    for y in (650,1350):
        light(-73400,side*y)
    # Follow the return corners, with a protected gap at the frame opening.
    for track in (1850,2350):
        along_x('Aft return red floor stripe',-73400,-65000,side*track,z+.18,z+.28,red)
    along_y('Aft return red floor stripe',-73400,*sorted((side*243,side*2100)),z+.18,z+.28,red)

# The transfer crossing already has a walking surface. Restore its visible
# finish over that footprint while keeping the fighter opening and collision.
for a,b in ((-42700,-12700),(4381,4409)):
    block('Deck 11 matched walking-surface finish',a,b,-300,300,z-1,z+.05,tile)
for side in (-1,1):
    along_x('Deck 11 continuous red floor navigation stripe',-73400,69739,side*243,z+.18,z+.28,red)
    # Small stripe inlays across the existing enclosed lift bypasses.
    along_x('Deck 11 lift bypass floor stripe',69739,70160,side*243,z+.18,z+.28,red)

# Match the missing red wall stripe to every solid wall section along the spine,
# without running a stripe across an open doorway or a frame.
for a in actors.get_all_level_actors():
    if not isinstance(a,unreal.StaticMeshActor) or a.get_editor_property('hidden'):
        continue
    name=a.get_actor_label().lower()
    if 'wall' not in name and 'bulkhead' not in name and 'sealed future' not in name:
        continue
    c,e=a.get_actor_bounds(False)
    face=abs(c.y)-e.y
    if not (299.8<=face<=302.5 and 3<e.y<40 and e.x>18
            and c.z-e.z<z+98<c.z+e.z-8 and -73700<c.x<69743):
        continue
    side=-1 if c.y<0 else 1
    along_x('Deck 11 wall stripe splice',c.x-e.x+.05,c.x+e.x-.05,side*(face-2.5),
            z+98,z+106,red,1)

def plaque(label,x,y,yaw,width=210,icons=()):
    height=z+255
    block('Deck 11 frame header',x-width/2,x+width/2,y-2,y+2,height-20,height+20,trim,False,sign_folder)
    facing=1 if yaw==90 else -1
    glyph_face=y+3*facing
    t=spawn(unreal.TextRenderActor,'Deck 11 header text',(x-12*len(icons),glyph_face,height),
            sign_folder,yaw).text_render
    t.set_text(label)
    t.set_world_size(15)
    t.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    t.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)

    def pixel(x0,x1,z0,z1):
        block('Deck 11 header pictogram',x0,x1,glyph_face-1,glyph_face+1,
              height+z0,height+z1,icon,False,sign_folder)

    for index,kind in enumerate(icons):
        cx=x+facing*(width/2-20-index*24)
        if kind=='stairs':
            for step in range(4):
                dx=-10+5*step
                pixel(cx+dx,cx+dx+5,-9,-6+5*step)
        else:
            for dx in (-9,7):
                pixel(cx+dx,cx+dx+2,-9,9)
            for dz in (-9,7):
                pixel(cx-7,cx+7,dz,dz+2)
            pixel(cx-1,cx+1,-7,7)
            pixel(cx-4,cx-2,-2,4)
            pixel(cx+2,cx+4,-2,4)

for number,points in sorted(headers.items()):
    x=sum(points)/len(points)
    for side in (-1,1):
        # The wall immediately before the opening provides the physical mount.
        plaque(f'D11-F{number:02d}-C',x+375,side*296,-side*90)

for side in (-1,1):
    plaque('OPS - STAIRS / LIFTS',63560,side*296,-side*90,300,('stairs','lift'))
    plaque('CATWALK - PILOT LIFT',69920,side*295,-side*90,280,('lift',))
    plaque('FLIGHT DECK STAIRS',70070,side*9490,-side*90,240,('stairs',))
    plaque('FREIGHT LIFT',11600,side*3790,-side*90,235,('lift',))
    plaque('D11-F10 - AFT RETURN',-73250,side*2378,-side*90,250)

assert levels.save_current_level()
export_layout(start)
unreal.log('ORION_D11_CORRIDOR_FINISH_AND_WAYFINDING_BAKED')
unreal.SystemLibrary.quit_editor()
