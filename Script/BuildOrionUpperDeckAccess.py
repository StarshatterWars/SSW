"""Add walkable Decks 6 and 5 and connect both routes to Deck 7."""
from math import ceil

import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion Deck 5 and 6'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
cube = assets.load_asset('/Engine/BasicShapes/Cube')
slate = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
matte = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
step = assets.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/'
                         'Fenris_Corridor_StairStep_01_001')
assert cube and slate and matte and step


def spawn(cls, label, x,y,z,yaw=0):
    actor = actors.spawn_actor_from_class(cls,unreal.Vector(100*x,100*y,100*z),unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


def box(label, x0,x1,y0,y1,z0,z1, material=matte, model=cube, collision=True):
    assert x0<x1 and y0<y1 and z0<z1,label
    bounds = model.get_bounds()
    scale = unreal.Vector(50*(x1-x0)/bounds.box_extent.x,50*(y1-y0)/bounds.box_extent.y,
                          50*(z1-z0)/bounds.box_extent.z)
    center = (x0+x1)/2,(y0+y1)/2,(z0+z1)/2
    origin = bounds.origin
    actor = spawn(unreal.StaticMeshActor,label,center[0]-origin.x*scale.x/100,
                  center[1]-origin.y*scale.y/100,center[2]-origin.z*scale.z/100)
    actor.set_actor_scale3d(scale)
    mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(model)
    if model == cube:
        mesh.set_material(0,material)
    mesh.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    return actor


def sign(text,x,y,z,yaw):
    component = spawn(unreal.TextRenderActor,text,x,y,z,yaw).get_component_by_class(unreal.TextRenderComponent)
    component.set_text(text)
    component.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    component.set_text_render_color(unreal.Color(226,238,241,255))
    component.set_world_size(23)


def light(x,y,z):
    component = spawn(unreal.PointLight,'Upper deck center light',x,y,z).get_component_by_class(unreal.PointLightComponent)
    component.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
    component.set_intensity(950.)
    component.set_attenuation_radius(960.)
    component.set_cast_shadows(False)


for actor in actors.get_all_level_actors():
    label = actor.get_actor_label()
    if str(actor.get_folder_path()) == FOLDER or label in (
            'Deck 7 / PORT approach outboard wall','Deck 7 / STARBOARD approach outboard wall'):
        assert actors.destroy_actor(actor)
    elif label.startswith(('Secondary medical and casualty staging / white-box deck',
                           'Stores and fleet services / white-box deck',
                           'Environmental services / white-box deck',
                           'Flight planning and training classrooms / white-box deck')):
        actor.set_actor_hidden_in_game(True)

for side, bearing in ((-1,'PORT SIDE'),(1,'STARBOARD SIDE')):
    def part(label,a,b,c,d,low,high,material=matte,model=cube,collision=True):
        c,d=sorted((side*c,side*d))
        return box(f'{bearing} {label}',a,b,c,d,low,high,material,model,collision)

    for a,b in ((7.5,25.),(31.5,64.)):
        part('Deck 7 approach corridor wall',632.61,632.77,a,b,38.,41.6)
    part('Deck 7 stair portal header',632.61,632.77,25.,31.5,41.02,41.6)
    part('Deck 7 connector floor',632.75,643.36,25.,34.,37.75,38.,slate)
    part('Deck 7 connector inboard wall',632.75,643.36,24.84,25.,38.,41.8)
    part('Deck 7 connector outer wall',632.75,635.12,31.5,31.66,38.,41.8)
    part('Deck 7 connector ceiling',632.75,643.36,25.,34.,41.8,42.02,slate)
    part('Deck 7 connector end wall',643.22,643.38,25.,34.,38.,41.8)
    sign('DECK 7  /  STAIRS UP TO 6 AND 5',641.8,side*29.,40.95,180)
    light(637.,side*28.5,41.5)

    for bottom,top in ((38.,51.),(51.,72.)):
        rise=(top-bottom)/4
        for flight in range(4):
            base=bottom+flight*rise
            lane=637. if flight%2==0 else 641.3
            count=ceil(rise/.175)
            run=13./count
            for i in range(count):
                a=34.+i*run if flight%2==0 else 47.-(i+1)*run
                height=base+(i+1)*rise/count
                part('Fenris stair tread',lane-1.66,lane+1.66,a,a+run,height-.12,height+.005,
                     slate,step,False)
                part('stair riser collision',lane-1.66,lane+1.66,a,a+run,height-.18,height,slate
                     ).set_actor_hidden_in_game(True)
            if flight<3:
                low,high=(47.,51.) if flight%2==0 else (30.,34.)
                z=base+rise
                part('four metre turn landing',635.13,643.16,low,high,z-.24,z,slate)
                light(639.15,side*(low+high)/2,z+2.8)
                if flight%2:
                    part('turn landing front guard',635.13,643.16,29.87,30.03,z,z+1.15)
    part('stair enclosure inboard wall',634.97,635.13,30.,51.05,41.81,76.30)
    part('stair enclosure inboard base wall',634.97,635.13,33.99,51.05,38.,41.83)
    part('stair enclosure outboard wall',643.07,643.23,30.,51.05,41.81,76.30)
    part('stair enclosure outboard base wall',643.07,643.23,33.99,51.05,38.,41.83)
    part('stair enclosure aft wall',634.97,643.23,50.89,51.05,38.,76.30)
    part('stair dividing wall',638.99,639.16,34.,47.,38.,73.05)
    part('stair enclosure roof',634.97,643.23,30.,51.05,76.3,76.52,slate)
    for low,high in ((41.81,51.),(54.6,72.),(75.6,76.3)):
        part('stair enclosure forward wall',634.97,643.23,29.84,30.,low,high)
    for number,z,start in ((6,51.,'MEDICAL AND RESEARCH'),(5,72.,'FLIGHT PLANNING AND BRIEFING')):
        part(f'Deck {number} arrival landing',635.13,643.07,29.98,34.,z-.24,z,slate)
        part(f'Deck {number} corridor floor',619.,656.,22.,30.,z-.24,z,slate)
        part(f'Deck {number} corridor ceiling',619.,656.,22.,34.,z+3.6,z+3.82,slate)
        part(f'Deck {number} corridor aft wall',618.84,619.,22.,30.,z,z+3.6)
        part(f'Deck {number} corridor forward wall',656.,656.16,22.,30.,z,z+3.6)
        for a,b in ((619.,635.13),(643.07,656.)):
            part(f'Deck {number} corridor stair wall',a,b,29.91,30.07,z,z+3.6)
        for a,b,title in ((619.,636.5,start),(638.,656.,'CREW SUPPORT')):
            door=(a+b)/2
            part(title+' floor',a,b,8.,22.,z-.24,z,slate)
            part(title+' ceiling',a,b,8.,22.,z+3.6,z+3.82,slate)
            part(title+' rear wall',a,b,7.84,8.,z,z+3.6)
            for edge in (a,b):
                part(title+' side wall',edge-.08,edge+.08,8.,22.,z,z+3.6)
            for x0,x1 in ((a,door-1.45),(door+1.45,b)):
                part(title+' doorway jamb',x0,x1,21.9,22.07,z,z+3.6)
            part(title+' doorway header',door-1.45,door+1.45,21.9,22.07,z+2.55,z+3.6)
            sign(title,door,side*22.14,z+3.03,side*90)
            for x in (a+4,b-4):
                light(x,side*15.,z+3.28)
        for x in (624.,633.,642.,651.):
            light(x,side*26.,z+3.28)
        sign(f'DECK {number}  /  {bearing}',639.13,side*30.4,z+3.22,side*90)

assert levels.save_current_level()
unreal.log('ORION_DECKS_5_TO_7_SAVED')
