"""Install a straight vertical personnel lift between the bridge and Deck 11."""
from math import cos, sin, radians
import unreal

MAP='/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER='Orion vertical bridge lift'
levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
cube=assets.load_asset('/Engine/BasicShapes/Cube')
screen=assets.load_asset('/Game/Models/Orion/LaunchBay/SM_OfficeDesk_Screen_Square')
display=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingLocatorDisplay')
matte=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
floor=assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
assert all((cube,screen,matte,floor))
x,y=127.,5.
lower,upper=-2.341747139,165.6
travel=(upper-lower)*100
stops=[(11,lower),(10,1.858252861),(9,18.3),(8,28.25),(7,38.),
       (6,51.),(5,72.),(4,109.),(3,144.10),(2,upper)]

def spawn(cls,label,point,yaw=0):
    actor=actors.spawn_actor_from_class(cls,point,unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor

def box(label,a,b,c,d,z0,z1,material=matte,collision=True):
    assert a<b and c<d and z0<z1,(label,a,b,c,d,z0,z1)
    actor=spawn(unreal.StaticMeshActor,label,unreal.Vector(50*(a+b),50*(c+d),50*(z0+z1)))
    actor.set_actor_scale3d(unreal.Vector(b-a,d-c,z1-z0))
    component=actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(cube)
    component.set_material(0,material)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    return actor

def mark(a,b,z,yaw,lines):
    p=unreal.Vector(a*100,b*100,z*100)
    f=unreal.Vector(cos(radians(yaw)),sin(radians(yaw)),0)
    bounds=screen.get_bounds()
    e=bounds.box_extent
    scale=unreal.Vector(80/(2*e.x),13/(2*e.y),80/(2*e.z))
    o=bounds.origin
    offset=unreal.MathLibrary.rotate_angle_axis(unreal.Vector(o.x*scale.x,o.y*scale.y,o.z*scale.z),
                                               yaw+90,unreal.Vector(0,0,1))
    housing=spawn(unreal.StaticMeshActor,'Bridge lift square panel',p-offset,yaw+90)
    housing.set_actor_scale3d(scale)
    comp=housing.get_component_by_class(unreal.StaticMeshComponent)
    comp.set_static_mesh(screen)
    comp.set_collision_profile_name('NoCollision')
    face=spawn(unreal.StaticMeshActor,'Bridge lift square panel face',p+f*8,yaw)
    face.set_actor_scale3d(unreal.Vector(.009,.67,.67))
    comp=face.get_component_by_class(unreal.StaticMeshComponent)
    comp.set_static_mesh(cube)
    comp.set_material(0,display or matte)
    comp.set_collision_profile_name('NoCollision')
    for i,line in enumerate(lines):
        sign=spawn(unreal.TextRenderActor,'Bridge lift panel text',p+f*9+unreal.Vector(0,0,14-i*15),yaw)
        text=sign.get_component_by_class(unreal.TextRenderComponent)
        text.set_text(line)
        text.set_world_size(9)
        text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)

def light(a,b,z):
    actor=spawn(unreal.PointLight,'Bridge lift route light',unreal.Vector(100*a,100*b,100*z))
    lamp=actor.get_component_by_class(unreal.PointLightComponent)
    lamp.set_intensity(850.)
    lamp.set_attenuation_radius(1100.)
    lamp.set_cast_shadows(False)

for actor in actors.get_all_level_actors():
    label=actor.get_actor_label()
    if str(actor.get_folder_path()).startswith(FOLDER):
        assert actors.destroy_actor(actor)
    elif label.startswith('Officers-area cross passage wall'):
        center,_=actor.get_actor_bounds(False)
        if abs(center.z/100-lower-1.79)<.08 and min(abs(center.x-57000.),abs(center.x-57400.))<10:
            assert actors.destroy_actor(actor)
    elif label.startswith('Deck 11 mess cross passage jamb'):
        center,extent=actor.get_actor_bounds(False)
        if (abs(center.y+400.)<10 and abs(center.z/100-lower-1.8)<.1
                and abs(center.x-extent.x-57400.)<12 and abs(center.x+extent.x-62000.)<12):
            assert actors.destroy_actor(actor)
    elif 'crew connecting wall side' in label or 'crew connector wall' in label:
        center,extent=actor.get_actor_bounds(False)
        if (abs(center.z/100-lower-1.75)<.4 and -335<center.y<-270
                and center.x+extent.x>61825 and center.x-extent.x<61987):
            assert actors.destroy_actor(actor)
    elif label.startswith('Dorsal bypass aisle'):
        center,extent=actor.get_actor_bounds(False)
        if (abs(center.x+extent.x-13200)<15 and abs(center.x-extent.x-8295)<15
                and abs(center.z+extent.z-upper*100)<4 and center.y>0):
            assert actors.destroy_actor(actor)

# Cut only the top landing aperture. Manny can pass around the shaft in the dorsal corridor.
for a,b,c,d in ((82.95,124.98,2.87,8.0),(129.02,132.,2.87,8.0),
                (124.98,129.02,2.87,3.28),(124.98,129.02,6.72,8.0)):
    box('Bridge lift deck aperture surround',a,b,c,d,upper-.24,upper,floor)
for edge in (3.25,6.75):
    box('Bridge lift shaft side wall',124.9,129.1,edge-.08,edge+.08,lower,upper+3.72)
box('Bridge lift shaft rear wall',129.01,129.12,3.17,6.83,lower,upper+3.72)
for (_,z),(_,next_z) in zip(stops,stops[1:]):
    box('Bridge lift shaft front wall',124.91,125.05,3.17,6.83,z+2.57,next_z)
for deck,z in stops[1:-1]:
    box('Bridge lift landing floor',121.7,125.01,3.17,6.83,z-.22,z,floor)
    box('Bridge lift landing ceiling',121.7,125.01,3.17,6.83,z+2.8,z+3.,floor)
    box('Bridge lift landing end wall',121.62,121.78,3.17,6.83,z,z+2.8)
    for edge in (3.17,6.83):
        box('Bridge lift landing side wall',121.7,125.05,edge-.08,edge+.08,z,z+2.8)
    light(123.2,5.,z+2.58)
    mark(121.81,5.,z+1.55,0,(f'DECK {deck:02d}','LIFT LANDING'))
box('Bridge lift shaft top lintel',124.91,125.05,3.17,6.83,upper+2.57,upper+3.72)
box('Bridge lift shaft roof',124.9,129.12,3.17,6.83,upper+3.72,upper+3.89,floor)

# Connect the landing under the bridge to the existing ops mezzanine passage.
for a,b in ((121.,570.),(574.,605.1),(617.8,633.05)):
    box('Deck 11 bridge lift connector floor',a,b,-3.,3.,lower-.24,lower,floor)
    box('Deck 11 bridge lift connector ceiling',a,b,-3.,3.,lower+3.57,lower+3.77,floor)
    box('Deck 11 connector starboard wall',max(a,125.01),b,2.92,3.08,lower,lower+3.58)
for a,b in ((121.,570.),(574.,599.93),(620.,633.05)):
    box('Deck 11 connector port wall',a,b,-3.08,-2.92,lower,lower+3.58)

# Keep the central staircase intact and bypass it beside the officers' mess.
box('Officers mess retained inboard wall',574.,599.93,-4.09,-3.91,lower,lower+3.6)
box('Bridge lift stair bypass deck',599.93,620.,-4.,-2.96,lower-.24,lower,floor)
box('Bridge lift stair bypass ceiling',599.93,620.,-6.36,-2.92,lower+3.57,lower+3.77,floor)
box('Bridge lift stair bypass wall',599.93,620.,-6.45,-6.29,lower,lower+3.58)
box('Bridge lift stair bypass approach return',599.84,600.,-6.37,-3.,lower,lower+3.58)
box('Bridge lift stair bypass far return',619.91,620.07,-6.37,-3.,lower,lower+3.58)
for a,b in ((617.02,618.25),(619.87,636.03)):
    box('Original crew connector solid wall',a,b,-3.20,-3.00,lower-.02,lower+3.58)
box('Bridge lift bypass portal header',618.25,619.87,-3.20,-3.00,lower+2.38,lower+3.58)
for station in (601.,609.,618.):
    light(station,-4.88,lower+3.3)
mark(610.,-6.17,lower+1.62,90,('DECK 11','OPS / BRIDGE BYPASS'))

for edge in (570.,574.):
    for a,b in ((-4.,-3.),(3.,4.)):
        box('Recessed mess crossing side return',edge-.08,edge+.08,a,b,lower,lower+3.58)
box('Deck 11 bridge lift landing deck',121.,125.01,3.,7.5,lower-.24,lower,floor)
box('Deck 11 bridge lift landing ceiling',121.,125.01,3.,7.5,lower+3.57,lower+3.77,floor)
box('Deck 11 bridge lift landing end wall',120.98,121.13,-3.,7.5,lower,lower+3.58)
box('Deck 11 lift landing outboard wall',121.,125.01,7.42,7.58,lower,lower+3.58)
for start,end in ((3.,3.28),(6.72,7.5)):
    box('Deck 11 bridge lift landing side return',124.91,125.08,start,end,lower,lower+3.58)

lift=spawn(unreal.OrionLiftActor,'Bridge mezzanine personnel lift',
           unreal.Vector(x*100,y*100,(lower-.1)*100),180)
lift.set_editor_property('travel_centimeters',travel)
lift.set_editor_property('speed_centimeters',1850.)
lift_stops=[]
for deck,z in stops:
    stop=unreal.OrionLiftStop()
    stop.set_editor_property('deck',deck)
    stop.set_editor_property('height',(z-lower)*100)
    lift_stops.append(stop)
lift.set_editor_property('stops',lift_stops)
for name,position,scale,material in (
    ('platform',(0,0,0),(4.04,3.42,.2),floor),
    ('lower_gate',(200,0,65),(.1,3.4,1.1),matte),
    ('upper_gate',(200,0,travel+65),(.1,3.4,1.1),matte),
    ('cabin_door_port',(184,-123,140),(.065,.8,2.6),matte),
    ('cabin_door_starboard',(184,123,140),(.065,.8,2.6),matte),
):
    part=lift.get_editor_property(name)
    part.set_static_mesh(cube)
    part.set_material(0,material)
    part.set_relative_scale3d(unreal.Vector(*scale))
    part.set_relative_location(unreal.Vector(*position),False,True)

# Cabin trim moves with the native platform and is exported with the lift.
keep=unreal.AttachmentRule.KEEP_WORLD
platform=lift.get_editor_property('platform')
cabin=[box('Bridge lift cabin back',128.9,129.,3.34,6.66,lower,lower+2.65),
       box('Bridge lift cabin roof',125.04,129.,3.34,6.66,lower+2.65,lower+2.78,floor)]
for a,b in ((3.31,3.39),(6.61,6.69)):
    cabin.append(box('Bridge lift cabin side wall',125.04,129.,a,b,lower,lower+2.65))
for part in cabin:
    part.get_component_by_class(unreal.StaticMeshComponent).set_mobility(unreal.ComponentMobility.MOVABLE)
    part.attach_to_component(platform,'',keep,keep,keep,False)
    assert part.get_attach_parent_actor()==lift
for a in range(130,632,18):
    light(a,0.,lower+3.37)
for a in range(148,632,48):
    mark(a,2.84,lower+1.62,-90,('DECK 11','BRIDGE LIFT / AFT'))
for z,deck,destination in ((lower,'DECK 11','BRIDGE EXPRESS'),(upper,'DECK 02','OPS MEZZANINE')):
    mark(124.83,3.79,z+2.91,180,(deck,destination))
    light(123.15,5.,z+3.12)

assert levels.save_current_level()
unreal.log(f'ORION_VERTICAL_BRIDGE_LIFT_SAVED travel_cm={travel:.2f}')
