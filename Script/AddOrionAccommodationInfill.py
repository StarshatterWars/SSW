"""Close the accommodation gaps above Deck 10 with furnished-deck reservations."""
from math import ceil

import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion accommodation infill'
DECK_10 = 1.858252861
DECK_11 = DECK_10 - 4.2
CREW_FLOORS = (DECK_10, DECK_11, DECK_11-4.2)
LEVELS = (DECK_10, 6.05, 10.24, 14.43, 18.30, 23.18, 28.25)


def stair_enclosure_height(index):
    if index + 1 == len(LEVELS):
        return 3.24
    return LEVELS[index + 1] - LEVELS[index] + .02


levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)


def load(path):
    asset=assets.load_asset(path)
    assert asset,path
    return asset


cube=load('/Engine/BasicShapes/Cube')
steel=load('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
step=load('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/Fenris_Corridor_StairStep_01_001')
pack='/Game/SciFiOrionMarsLivingQuarters/Meshes/'
lining=load(pack+'BedroomMeshes/SM_BedroomWallPanel')
ceiling=load(pack+'FloorCeilMeshes/SM_BedroomCeiling-3-V02')
bar=load(pack+'StackKitchMeshes/SM_BarTopStraight')
dispenser=load(pack+'StackKitchMeshes/SM_StackingBox_D_DrinkMachine')
mess_table=load(pack+'FurnitureMeshes/SM_Table_B')
chair=load(pack+'FurnitureMeshes/SM_Chair_Dinning')
operations='/Game/OrionMarsOperations/Meshes/Furniture/'
coffee_table=load(operations+'SM_CoffeeTable_C')
mug=load(operations+'SM_CoffeeMug__3_')
medbay='/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Medbay/'
treatment_bed=load(medbay+'Fenris_Medbay_Prop_MedBed01_002')
med_cabinet=load(medbay+'Fenris_Medbay_Prop_Furniture01_001')


def spawn(cls,label,x,y,z,yaw=0):
    actor=actors.spawn_actor_from_class(cls,unreal.Vector(x*100,y*100,z*100),unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


def mesh(label,model,x,y,z,dx,dy,dz,collision=True):
    bounds=model.get_bounds()
    ext=bounds.box_extent
    scale=unreal.Vector(dx*50/ext.x,dy*50/ext.y,dz*50/ext.z)
    origin=bounds.origin
    actor=spawn(unreal.StaticMeshActor,label,x-origin.x*scale.x/100,
                y-origin.y*scale.y/100,z-origin.z*scale.z/100)
    actor.set_actor_scale3d(scale)
    component=actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(model)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    if model==cube:
        component.set_material(0,steel)
    return component


scene=actors.get_all_level_actors()
for actor in scene:
    if str(actor.get_folder_path())==FOLDER and not actor.get_actor_label().startswith(
            ('Window deck connection jamb','Mess annex connection jamb','Freight opening return')):
        assert actors.destroy_actor(actor)
scene=actors.get_all_level_actors()

for side in (-1,1):
    for actor in scene:
        if not actor.get_actor_label().startswith('Inboard wing bulkhead'):
            continue
        p=actor.get_actor_location()
        floor=min(CREW_FLOORS,key=lambda z:abs(p.z/100-z-1.8))
        if p.y*side<=0 or abs(p.z/100-floor-1.8)>.05:
            continue
        for start,end in ((3.,9.),(13.,51.)):
            mesh('Mess annex connection jamb',cube,620.09,side*(start+end)/2,
                 floor+1.8,.18,end-start,3.6)
        mesh('Mess annex connection jamb header',cube,620.09,side*11,floor+3.15,.18,4,.9)
        assert actors.destroy_actor(actor)
    scene=actors.get_all_level_actors()
    for actor in scene:
        if not actor.get_actor_label().startswith('Stair end enclosure'):
            continue
        position=actor.get_actor_location()
        if position.y*side>0 and abs(position.z/100-DECK_10-1.8)<.06:
            # Open the bypass aisle only. The guard across the old stair stays.
            scale=actor.get_actor_scale3d()
            position.x=631.15*100
            scale.x=3.68
            actor.set_actor_scale3d(scale)
            actor.set_actor_location(position,False,False)

    for actor in scene:
        if 'central rooms rear wall' not in actor.get_actor_label():
            continue
        position=actor.get_actor_location()
        if abs(position.y/100-side*11.77)>.12:
            continue
        scale=actor.get_actor_scale3d()
        left=position.x/100-scale.x/2
        right=position.x/100+scale.x/2
        if not left<633<636<right:
            continue
        for a,b in ((left,633.),(636.,right)):
            mesh('Window deck connection jamb',cube,(a+b)/2,position.y/100,position.z/100,b-a,scale.y,scale.z)
        assert actors.destroy_actor(actor)
    scene=actors.get_all_level_actors()

    for index,z in enumerate(LEVELS):
        def box(label,x,y,local_z,dx,dy,dz):
            mesh(label,cube,x,side*y,z+local_z,dx,dy,dz)

        # The outboard return connects each pair of landings without crossing the shaft.
        box('Infill stair bypass',634.5,70,-.12,3,12.04,.24)
        box('Infill stair landing',631.1,65,-.12,3.8,2,.24)
        box('Infill stair landing',631.1,75,-.12,3.8,2,.24)
        enclosure = stair_enclosure_height(index)
        box('Infill stair end enclosure',632.5,75.93,enclosure/2,7,.14,enclosure)
        box('Infill stair shaft side',629.15,70,enclosure/2,.16,12,enclosure)
        box('Infill stair bypass wall',635.92,70,enclosure/2,.16,12,enclosure)
        box('Infill stair inner guard',632.92,70,.55,.16,8,1.1)

        if index>0:
            existing_window_deck = z in (18.30,28.25)
            near = 11.80 if existing_window_deck else 4.
            left = 624.16 if existing_window_deck else 620.
            wing_x=(left+636)/2
            wing_y=(near+64)/2
            wing_width=636-left
            box('Infill deck wing',wing_x,wing_y,-.12,wing_width,64-near,.24)
            box('Infill deck exterior wall',left+.10,wing_y,1.65,.20,64-near,3.30)
            box('Infill circulation wall',635.9,wing_y,1.65,.20,64-near,3.30)
            box('Infill near end wall',(left+633)/2,near+.10,1.65,633-left,.2,3.3)
            if not existing_window_deck:
                box('Closed intermediate deck end',634.5,near+.10,1.65,3,.2,3.3)
            box('Infill far end wall',(left+631.04)/2,63.91,1.65,631.04-left,.18,3.3)
            bays=ceil((64-near)/8)
            length=(64-near)/bays
            for bay in range(bays):
                y=near+(bay+.5)*length
                mesh('Living quarters interior ceiling',ceiling,wing_x,side*y,z+3.33,wing_width-.3,length,.22,False)
                mesh('Living quarters corridor wall lining',lining,635.76,side*y,z+1.64,.17,3.8,3.1,False)
                lamp=spawn(unreal.PointLight,'Infill deck light',634.4,side*y,z+3.03)
                component=lamp.get_component_by_class(unreal.PointLightComponent)
                component.set_intensity(430)
                component.set_attenuation_radius(570)
                component.set_cast_shadows(False)
            placard=spawn(unreal.TextRenderActor,f'Accommodation level {index}',634.9,side*60,z+2.35,side*-90)
            text=placard.get_component_by_class(unreal.TextRenderComponent)
            text.set_text(f'ACCOMMODATION LEVEL {index}')
            text.set_world_size(19)

        if index+1<len(LEVELS):
            rise=LEVELS[index+1]-z
            count=ceil(rise/.175)
            run=8/count
            for tread in range(count):
                y=66+(tread+.5)*run
                top=z+(tread+1)*rise/count
                mesh('Fenris infill stair tread',step,631.1,side*y,top-.07,3.55,run,.14,False)
                support=mesh('Infill stair support',cube,631.1,side*y,top-.075,3.55,run,.15)
                support.set_visibility(False)
        else:
            box('Upper stair opening guard',631.1,65.94,.55,3.55,.12,1.1)

    # Sample refreshment points in the existing walkable window galleries.
    for x,z in ((488.,28.25),(552.,18.30)):
        mesh('Rec gallery refreshment counter',bar,x,side*190.,z+.52,2.6,.75,1.04)
        mesh('Rec gallery hot drinks dispenser',dispenser,x+.58,side*190.,z+1.33,.55,.46,.58)
        mesh('Rec gallery coffee table',coffee_table,x,side*187.65,z+.245,1.15,.68,.49)
        mesh('Operations Center coffee mug',mug,x,side*187.65,z+.55,.12,.11,.12,False)
    for y in (24.,39.,54.):
        mesh('Shared mess table',mess_table,625.3,side*y,14.43+.39,2.65,1.18,.78)
        for x in (624.45,625.30,626.15):
            for dy in (-1.,1.):
                mesh('Shared mess chair',chair,x,side*(y+dy),14.43+.46,.51,.55,.92)

    for floor in CREW_FLOORS:
        # Repeat the dining halls on each main accommodation deck.
        crew=side>0
        name='Crew mess' if crew else 'Officers mess'
        left=560. if crew else 568.
        edge=41. if crew else 35.
        cx=(left+620)/2
        cy=side*(4+edge)/2
        mesh(name+' annex deck',cube,cx,cy,floor-.12,620-left,edge-4,.24)
        mesh(name+' annex ceiling',cube,cx,cy,floor+3.73,620-left,edge-4,.23)
        for y in (4.,edge):
            mesh(name+' annex side wall',cube,cx,side*y,floor+1.8,620-left,.18,3.6)
        for a,b in (((4.,16.),(19.,edge)) if crew else ((4.,edge),)):
            mesh(name+' annex end wall',cube,left+.09,side*(a+b)/2,floor+1.8,.18,b-a,3.6)
        for a,b in ((4.,9.),(13.,edge)):
            mesh(name+' annex entry wall',cube,619.92,side*(a+b)/2,floor+1.8,.16,b-a,3.6)
        for x in ((568.,577.,586.,595.,604.,613.) if crew else (575.,584.,593.,602.,611.)):
            for y in ((8.,14.5,21.,27.5,34.) if crew else (8.,14.5,21.,27.5)):
                mesh(name+' dining table',mess_table,x,side*y,floor+.39,2.65,1.18,.78)
                for dx in (-.85,0,.85):
                    for dy in (-1.,1.):
                        mesh(name+' dining chair',chair,x+dx,side*(y+dy),floor+.46,.51,.55,.92)
            lamp=spawn(unreal.PointLight,name+' ceiling light',x,cy,floor+3.42)
            light=lamp.get_component_by_class(unreal.PointLightComponent)
            light.set_intensity(1100)
            light.set_attenuation_radius(1850)
            light.set_cast_shadows(False)
        for x in (left+4,left+10):
            mesh(name+' serving counter',bar,x,side*(edge-1.25),floor+.52,3.,.8,1.04)
            mesh(name+' hot drinks dispenser',dispenser,x,side*(edge-1.25),floor+1.33,.55,.46,.58)
        if crew:
            mesh('Local medbay deck',cube,553.,18.,floor-.12,14.,14.,.24)
            mesh('Local medbay ceiling',cube,553.,18.,floor+3.73,14.,14.,.23)
            mesh('Local medbay end wall',cube,546.09,18.,floor+1.8,.18,14.,3.6)
            for y in (11.,25.):
                mesh('Local medbay side wall',cube,553.,y,floor+1.8,14.,.18,3.6)
            for a,b in ((11.,16.),(19.,25.)):
                mesh('Local medbay shared bulkhead',cube,559.91,(a+b)/2,floor+1.8,.18,b-a,3.6)
            mesh('Local medbay door header',cube,560.,17.5,floor+3.15,.2,3.,.9)
            for x in (548.6,552.2,555.8):
                mesh('Local medbay treatment bed',treatment_bed,x,22.,floor+.5,1.18,2.2,1.)
                lamp=spawn(unreal.PointLight,'Local medbay light',x,18.,floor+3.22)
                light=lamp.get_component_by_class(unreal.PointLightComponent)
                light.set_intensity(750)
                light.set_attenuation_radius(690)
                light.set_cast_shadows(False)
            mesh('Local medbay storage cabinet',med_cabinet,549.,11.66,floor+.9,3.,.62,1.8)
freight_stops = (
    ('14',-55.), ('13',-20.341747139), ('12',CREW_FLOORS[2]),
    ('11',DECK_11), ('10',DECK_10), ('10A',6.05), ('10B',10.24),
    ('10C',14.43), ('9',18.30), ('9A',23.18), ('8',28.25),
    ('7',38.), ('6',51.), ('5',72.), ('4',109.),
)
bottom=freight_stops[0][1]
top=freight_stops[-1][1]+5.
for side in (-1,1):
    # Both reviewed bays share a straight shaft envelope inside the hull.
    parking='Starboard Fighter parking' if side>0 else 'Port Fighter parking'
    for actor in actors.get_all_level_actors():
        label=actor.get_actor_label()
        p=actor.get_actor_location()
        if label.startswith(parking+' frontage') and p.x>3000:
            for a,b in ((32.,110.),(122.,130.)):
                mesh('Freight opening return at parking bulkhead',cube,(a+b)/2,side*34.2,
                     p.z/100,b-a,.4,actor.get_actor_scale3d().z)
            mesh('Freight opening return header',cube,116.,side*34.2,bottom+19.,12.,.4,30.2)
            assert actors.destroy_actor(actor)
        elif label.startswith(parking+' roof'):
            for a,b,c,d in ((-110.,110.,34.,84.),(122.,130.,34.,84.),
                             (110.,122.,34.,38.),(110.,122.,50.,84.)):
                mesh('Freight opening return around parking ceiling',cube,(a+b)/2,side*(c+d)/2,
                     p.z/100,b-a,d-c,actor.get_actor_scale3d().z)
            assert actors.destroy_actor(actor)
    for x in (110.1,121.9):
        mesh('Freight shaft side',cube,x,side*44,(bottom+top)/2,.2,12.,top-bottom)
    mesh('Freight shaft back',cube,116.,side*49.9,(bottom+top)/2,12.,.2,top-bottom)
    mesh('Freight shaft head',cube,116.,side*44,top,12.,12.,.2)
    mesh('Freight platform at cargo deck',cube,116.,side*44,bottom-.15,11.6,11.6,.3)
    previous=bottom-.1
    for number,z in freight_stops:
        if z>previous:
            mesh('Freight shaft front between stops',cube,116.,side*38.1,(previous+z)/2,
                 12.,.2,z-previous)
        previous=z+3.6
        mesh('Freight lift landing',cube,116.,side*34.1,z-.159 if number=='14' else z-.15,12.,7.8,.3)
        # Closed guard at every stop while the multi-stop controls are pending.
        mesh('Freight lift closed landing gate',cube,116.,side*38.04,z+1.52,11.8,.16,3.04)
        placard=spawn(unreal.TextRenderActor,f'Freight lift Deck {number}',116.,side*37.82,z+2.72,-90*side)
        text=placard.get_component_by_class(unreal.TextRenderComponent)
        text.set_text(f'FREIGHT LIFT / {number}')
        text.set_world_size(24)
    mesh('Freight shaft upper front',cube,116.,side*38.1,(previous+top)/2,12.,.2,top-previous)
mesh('Deck 14 cargo transfer connector',cube,696.,0.,bottom-.12,42.,14.,.24)
mesh('Deck 14 cargo marshalling aisle',cube,773.,0.,bottom-.12,112.,22.,.24)

assert levels.save_current_level()
unreal.log('ORION_ACCOMMODATION_INFILL saved four intermediate floors plus Deck 8/9 landings on both sides')
