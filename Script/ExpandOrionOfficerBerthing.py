"""Build three officer cabin wings using the standard windowless bedroom."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from OrionOfficerBedroomParts import furniture_from_blueprint, place_bedroom

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion officer accommodation wings'
FLOORS = ((10,1.858252861),(11,-2.341747139),(12,-6.541747139))
ROOMS_PER_ROW = 12
PITCH = 6.75
AFT, FORWARD = 487.,568.
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
cube = assets.load_asset('/Engine/BasicShapes/Cube')
matte = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
slate = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
lens = assets.load_asset('/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens')
assert cube and matte and slate and lens
parts = furniture_from_blueprint('C')


def spawn(cls,label,x,y,z,yaw=0):
    actor = actors.spawn_actor_from_class(cls,unreal.Vector(100*x,100*y,100*z),unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    return actor


def panel(label,a,b,c,d,low,high,material=matte,collision=True):
    assert a<b and c<d and low<high,label
    actor = spawn(unreal.StaticMeshActor,label,(a+b)/2,(c+d)/2,(low+high)/2)
    actor.set_actor_scale3d(unreal.Vector(b-a,d-c,high-low))
    mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh.set_static_mesh(cube)
    mesh.set_material(0,material)
    mesh.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    if not collision:
        mesh.set_cast_shadow(False)


def sign(label,x,y,z,yaw,size=21):
    text = spawn(unreal.TextRenderActor,label,x,y,z,yaw).get_component_by_class(unreal.TextRenderComponent)
    text.set_text(label)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    text.set_text_render_color(unreal.Color(229,238,242,255))
    text.set_world_size(size)


def lamp(x,y,z,strength,radius):
    light = spawn(unreal.PointLight,'Officer accommodation ceiling light',x,y,z
                  ).get_component_by_class(unreal.PointLightComponent)
    light.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
    light.set_intensity(strength)
    light.set_attenuation_radius(radius)
    light.set_cast_shadows(False)


if __name__ != '<run_path>':
    for actor in actors.get_all_level_actors():
        folder = str(actor.get_folder_path())
        if folder.startswith(FOLDER):
            assert actors.destroy_actor(actor)
        elif actor.get_actor_label() == 'Officers mess annex end wall':
            p = actor.get_actor_location()
            if abs(p.x-56809) < 4 and p.y < 0:
                assert actors.destroy_actor(actor)
        elif actor.get_actor_label().startswith('Crew lounge and quiet rooms / white-box deck'):
            actor.set_actor_hidden_in_game(True)

    count = 0
    for deck,z in FLOORS:
        folder = f'{FOLDER}/Deck {deck}/Shell'
        panel('Officer cabin wing deck',AFT,FORWARD,-29.,-11.,z-.24,z,slate)
        panel('Officer cabin wing ceiling',AFT,FORWARD,-29.,-11.,z+3.40,z+3.62,slate)
        for y in (-29.,-11.):
            panel('Officer cabin wing outer bulkhead',AFT,FORWARD,y-.09,y+.09,z,z+3.44)
        panel('Officer cabin wing aft bulkhead',AFT-.09,AFT+.09,-29.,-11.,z,z+3.44)
        for a,b in ((-35.,-22.2),(-17.8,-4.)):
            panel('Officer mess and berthing bulkhead jamb',568.,568.18,a,b,z,z+3.60)
        panel('Officer berthing passage header',568.,568.18,-22.2,-17.8,z+2.58,z+3.60)
        sign(f'DECK {deck}  /  OFFICER BERTHING  /  PORT SIDE',568.22,-20.,z+3.22,0,26)
        sign('OFFICERS MESS  /  FORWARD',567.96,-20.,z+3.17,180,24)
        sign(f'DECK {deck}  /  OFFICER BERTHING  /  AFT',487.14,-20.,z+2.85,0,26)
        for cell in range(ROOMS_PER_ROW):
            a=AFT+cell*PITCH
            b=a+PITCH
            x=(a+b)/2
            panel('Officer berthing corridor diffuser',x-.60,x+.60,-20.17,-19.83,
                  z+3.31,z+3.39,lens,False)
            lamp(x,-20.,z+3.18,650.,850.)
            for row,(low,high,wall,origin_y,yaw) in enumerate((
                    (-29.,-22.2,-22.2,-28.75,90),(-17.8,-11.,-17.8,-16.85,-90))):
                number=deck*100+2*cell+row+1
                for start,end in ((a,x-1.05),(x+1.05,b)):
                    panel('Officer cabin entry wall',start,end,wall-.095,wall+.095,z,z+3.4)
                panel('Officer cabin entry header',x-1.05,x+1.05,wall-.095,wall+.095,z+2.35,z+3.4)
                panel('Officer cabin dividing bulkhead',b-.10,b+.10,low,high,z,z+3.4)
                sign(f'OFFICER CABIN {number}',x,wall+(.11 if row==0 else -.11),z+2.83,yaw)
                lamp(x,(low+high)/2,z+3.20,460.,470.)
                place_bedroom(f'Deck {deck} / Cabin {number}',parts,
                              unreal.Vector(100*x-163.5,100*origin_y,100*z),folder=FOLDER+'/Furnishings')
                count += 1

    assert count == 72
    assert levels.save_current_level()
    unreal.log(f'ORION_OFFICER_WINGS_SAVED new={count} total=83')
