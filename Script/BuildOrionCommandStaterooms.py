"""Add command staterooms alongside Orion's Deck 2 bridge approach."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from OrionOfficerBedroomParts import furniture_from_blueprint, place_bedroom

MAP='/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER='Orion command staterooms'
levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
cube=assets.load_asset('/Engine/BasicShapes/Cube')
matte=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
slate=assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
screen=assets.load_asset('/Game/Models/Orion/LaunchBay/SM_OfficeDesk_Screen_Square')
display=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingLocatorDisplay')
leaf=assets.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_')
assert all((cube,matte,slate,screen,leaf))
parts=furniture_from_blueprint('C')
z=165.6

def spawn(cls,label,x,y,z,yaw=0):
    actor=actors.spawn_actor_from_class(cls,unreal.Vector(100*x,100*y,100*z),unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    return actor

def panel(label,a,b,c,d,low,high,material=matte,solid=True):
    c,d=sorted((c,d))
    assert a<b and c<d and low<high
    actor=spawn(unreal.StaticMeshActor,label,(a+b)/2,(c+d)/2,(low+high)/2)
    actor.set_actor_scale3d(unreal.Vector(b-a,d-c,high-low))
    component=actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(cube)
    component.set_material(0,material)
    component.set_collision_profile_name('BlockAll' if solid else 'NoCollision')
    return actor

def label_panel(x,side,text):
    yaw=-side*90
    p=unreal.Vector(x*100,side*786,100*(z+2.57))
    b=screen.get_bounds()
    e=b.box_extent
    scale=unreal.Vector(76/max(2*e.x,.1),13/max(2*e.y,.1),76/max(2*e.z,.1))
    origin=b.origin
    offset=unreal.MathLibrary.rotate_angle_axis(
        unreal.Vector(origin.x*scale.x,origin.y*scale.y,origin.z*scale.z),
        yaw+90,unreal.Vector(0,0,1))
    a=spawn(unreal.StaticMeshActor,'Stateroom square sign housing',(p.x-offset.x)/100,
            (p.y-offset.y)/100,(p.z-offset.z)/100,yaw+90)
    a.set_actor_scale3d(scale)
    mesh=a.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(screen)
    mesh.set_collision_profile_name('NoCollision')
    panel('Stateroom square sign face',x-.33,x+.33,side*7.776,side*7.783,
          z+2.24,z+2.90,display or matte,False)
    for line,height,size in (('COMMAND',2.66,8.5),(text,2.49,11)):
        a=spawn(unreal.TextRenderActor,'Stateroom sign',x,side*7.762,z+height,yaw)
        t=a.get_component_by_class(unreal.TextRenderComponent)
        t.set_text(line)
        t.set_world_size(size)
        t.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        t.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
        t.set_text_render_color(unreal.Color(220,245,249,255))

for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()).startswith(FOLDER):
        assert actors.destroy_actor(actor)
        continue
    if actor.get_actor_label().startswith('Dorsal corridor enclosure'):
        p,e=actor.get_actor_bounds(False)
        if abs((p.x-e.x)-10400)<15 and abs((p.x+e.x)-13200)<15 and abs(abs(p.y)-800)<20:
            assert actors.destroy_actor(actor)

count=0
for side,name in ((-1,'Port'),(1,'Starboard')):
    folder=f'{FOLDER}/{name}'
    panel('Command stateroom deck',104.,131.,side*8.,side*17.,z-.24,z,slate)
    panel('Command stateroom ceiling',104.,131.,side*8.,side*17.,z+4.16,z+4.38,slate)
    panel('Command stateroom outboard wall',104.,131.,side*16.91,side*17.09,z,z+4.18)
    panel('Stateroom corridor end return',131.,132.,side*7.91,side*8.09,z,z+4.18)
    for edge in (104.,113.,122.,131.):
        panel('Command stateroom separating wall',edge-.09,edge+.09,side*8.,side*17.,z,z+4.18)
    for cell in range(3):
        a=104.+9*cell
        b=a+9
        x=(a+b)/2
        number=cell+1 if side<0 else cell+4
        cabin=f'02-{number:02d}'
        folder=f'{FOLDER}/{name}/{cabin}'
        for start,end in ((a,x-.87),(x+.87,b)):
            panel('Command stateroom matte door jamb',start,end,side*7.91,side*8.09,z,z+4.18)
        panel('Command stateroom matte door header',x-.87,x+.87,side*7.91,side*8.09,z+2.10,z+4.18)
        door=spawn(unreal.PersonnelSlidingDoor,f'Command stateroom {cabin} automatic bulkhead',
                   x,side*8.,z+1.05,0)
        component=door.get_editor_property('leaf_mesh')
        component.set_static_mesh(leaf)
        bounds=leaf.get_bounds()
        scale=unreal.Vector(87/max(bounds.box_extent.x,1),10/max(bounds.box_extent.y,1),105/max(bounds.box_extent.z,1))
        component.set_relative_scale3d(scale)
        origin=bounds.origin
        component.set_relative_location(unreal.Vector(-origin.x*scale.x,-origin.y*scale.y,-origin.z*scale.z),
                                       False,True)
        label_panel(x+1.58,side,cabin)
        place_bedroom(f'Command stateroom {cabin}',parts,
                      unreal.Vector(x*100-163.5,-1620 if side<0 else 1060,z*100),folder=folder)
        for y in (11.1,15.1):
            light=spawn(unreal.PointLight,'Command stateroom ceiling light',x,side*y,z+3.92)
            source=light.get_component_by_class(unreal.PointLightComponent)
            source.set_intensity(575.)
            source.set_attenuation_radius(640.)
            source.set_cast_shadows(False)
        count+=1
assert count==6,count
assert levels.save_current_level()
unreal.log(f'ORION_COMMAND_STATEROOMS_SAVED count={count}')
