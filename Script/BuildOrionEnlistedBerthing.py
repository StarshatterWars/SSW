"""Block out 790 Orion enlisted berths in the review level."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion enlisted berthing'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)

cube = assets.load_asset('/Engine/BasicShapes/Cube')
wall = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
floor = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
block = assets.load_asset('/Game/SciFiOrionMarsLivingQuarters/Materials/MI_Decal_Block_Lines')
fenris = '/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/'
rack = assets.load_asset(fenris+'CrewQuarters/Fenris_CrewQuarters_Prop_BunkBed01')
toilet = assets.load_asset(fenris+'Bathroom/Fenris_Bathroom_Toilet')
sink = assets.load_asset(fenris+'Bathroom/Fenris_Bathroom_Prop_BathroomSink01_')
shower = assets.load_asset(fenris+'Bathroom/Fenris_Bathroom_ShowerHead')
assert all((cube,wall,floor,block,rack,toilet,sink,shower))
deck11 = -2.341747139

def spawn(cls,label,x,y,z,yaw=0):
    actor = actors.spawn_actor_from_class(cls,unreal.Vector(x*100,y*100,z*100),unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    return actor

def box(label,a,b,c,d,z0,z1,material=wall,mesh=cube):
    c,d = sorted((c,d))
    assert a<b and c<d and z0<z1,label
    bounds = mesh.get_bounds()
    scale = unreal.Vector((b-a)*50/bounds.box_extent.x,(d-c)*50/bounds.box_extent.y,
                          (z1-z0)*50/bounds.box_extent.z)
    origin = bounds.origin
    actor = spawn(unreal.StaticMeshActor,label,(a+b)/2-origin.x*scale.x/100,
                  (c+d)/2-origin.y*scale.y/100,(z0+z1)/2-origin.z*scale.z/100)
    actor.set_actor_scale3d(scale)
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(mesh)
    if mesh == cube:
        component.set_material(0,material)
    component.set_collision_profile_name('BlockAll')
    return actor

def sign(label,x,y,z,yaw,mark=False):
    actor = spawn(unreal.TextRenderActor,label,x,y,z,yaw)
    component = actor.get_component_by_class(unreal.TextRenderComponent)
    component.set_text(label)
    component.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    component.set_world_size(18)
    if mark:
        p = actor.get_actor_location() + actor.get_actor_right_vector()*115
        decal = spawn(unreal.DecalActor,label+' / berth marking',p.x/100,p.y/100,p.z/100,yaw)
        component = decal.get_component_by_class(unreal.DecalComponent)
        component.set_decal_material(block)
        component.set_editor_property('decal_size',unreal.Vector(18,12,12))

def light(x,y,z):
    component = spawn(unreal.PointLight,'Berthing ceiling light',x,y,z).get_component_by_class(unreal.PointLightComponent)
    component.set_intensity(650)
    component.set_attenuation_radius(900)
    component.set_cast_shadows(False)

def portal(label,x,y0,y1,opening0,opening1,z):
    for a,b in ((y0,opening0),(opening1,y1)):
        box(label+' jamb',x-.08,x+.08,a,b,z,z+3.50)
    box(label+' header',x-.08,x+.08,opening0,opening1,z+2.5,z+3.50)

def corridor(label,a,b,c,d,z):
    box(label+' deck',a,b,c,d,z-.24,z,floor)
    box(label+' ceiling',a,b,c,d,z+3.58,z+3.78,floor)

folder = FOLDER

def cross_passage(a,b,name):
    global folder
    folder=FOLDER+'/'+name
    for deck,z in ((7,38.),(6,51.),(5,72.)):
        corridor(name,a,b,-25.65,25.65,z)
        for edge in (a,b):
            box('Cross-ship passage wall',edge-.08,edge+.08,-25.65,25.65,z,z+3.58)
        for y in (-20.,-10.,0.,10.,20.):
            light((a+b)/2,y,z+3.35)
        for side in (-1,1):
            sign(name.upper(),(a+b)/2,side*25.70,z+2.90,side*90)


def officers_cross_passage():
    global folder
    folder=FOLDER+'/Deck 11 officers mess cross passage'
    z=deck11
    a,b=570.,574.
    for actor in actors.get_all_level_actors():
        label=actor.get_actor_label()
        p=actor.get_actor_location()
        if (label in ('Crew mess annex side wall','Officers mess annex side wall')
                and abs(abs(p.y)-400)<5 and abs(p.z/100-z-1.8)<.05):
            assert actors.destroy_actor(actor)
    for y,left in ((-4.,568.),(4.,560.)):
        for x0,x1 in ((left,a),(b,620.)):
            box('Deck 11 mess cross passage jamb',x0,x1,y-.09,y+.09,z,z+3.6)
        box('Deck 11 cross passage header',a,b,y-.09,y+.09,z+2.5,z+3.6)
    corridor('Officers-area transverse passage',a,b,-4.0,4.0,z)
    for x in (a,b):
        box('Officers-area cross passage wall',x-.08,x+.08,-4.,4.,z,z+3.58)
    light(572.,0.,z+3.35)
    sign('PORT  /  OFFICERS MESS',572.,4.13,z+2.9,90)
    sign('STARBOARD  /  CREW MESS',572.,-4.13,z+2.9,-90)


if __name__ != '<run_path>':
    scene = actors.get_all_level_actors()
    folder = FOLDER
    for actor in scene:
        label = actor.get_actor_label()
        p = actor.get_actor_location()
        if str(actor.get_folder_path()).startswith(FOLDER):
            assert actors.destroy_actor(actor)
        elif (label.endswith(('Deck 5 corridor aft wall','Deck 6 corridor aft wall'))
              or label.endswith('approach inboard wall')):
            assert actors.destroy_actor(actor)
        elif label=='Habitation crossover end bulkhead':
            assert actors.destroy_actor(actor)
        elif label.startswith('Crew services expansion reserve / white-box deck'):
            actor.set_actor_hidden_in_game(True)
        elif label=='Officer cabin wing aft bulkhead' and abs(p.z/100-deck11-1.72)<.03:
            assert actors.destroy_actor(actor)
        elif label=='Inboard wing bulkhead' and p.y < 0 and abs(p.z/100-deck11-1.8)<.03:
            assert actors.destroy_actor(actor)

    capacity = 0
    def wing(deck,z,side,aft,center,length,bunks,first):
        global folder, capacity
        direction = 'Port' if side<0 else 'Starboard'
        base_folder = f'{FOLDER}/Deck {deck:02d}/{direction}'
        folder = base_folder
        end = aft+length*len(bunks)
        y = lambda value: side*(center+value)
        corridor('Berthing wing',aft,end,y(-12),y(12),z)
        for offset in (-12,12):
            box('Berthing wing side wall',aft,end,y(offset-.08),y(offset+.08),z,z+3.6)
        box('Berthing wing aft wall',aft-.08,aft+.08,y(-12),y(12),z,z+3.6)
        for cell,number in enumerate(bunks):
            a = aft+cell*length
            b = a+length
            x = (a+b)/2
            berth = first+cell
            folder = f'{base_folder}/Berth {deck:02d}-{berth:02d}'
            for offset in (-1,1):
                low,high=sorted((y(offset*2.25),y(offset*12)))
                box('Room dividing wall',a-.08,a+.08,low,high,z,z+3.6)
                if offset==1:
                    for c,d in ((a,x-1.3),(x+1.3,b)):
                        box('Berth entrance partition',c,d,y(2.17),y(2.33),z,z+3.6)
                    box('Berth door header',x-1.3,x+1.3,y(2.17),y(2.33),z+2.45,z+3.6)
                    sign(f'BERTH {deck:02d}-{berth:02d}  /  {number} CREW',x,y(2.15),z+2.88,-side*90,True)
                    for index in range(number//2):
                        xx = a+1.25+(index%5)*2.07
                        yy = 8.9 if index<5 else 4.5
                        box('Fenris two-tier crew rack',xx-.56,xx+.56,y(yy),y(yy+2.1),z,z+1.86,mesh=rack)
                    light(x,y(7),z+3.35)
                elif cell%2==0:
                    # Shared head and washroom on the opposite side of the corridor.
                    for c,d in ((a,x-1.15),(x+1.15,b)):
                        box('Communal head frontage',c,d,y(-2.17),y(-2.33),z,z+3.6)
                    box('Communal head door header',x-1.15,x+1.15,y(-2.17),y(-2.33),z+2.45,z+3.6)
                    sign('COMMUNAL HEAD',x,y(-2.15),z+2.8,side*90)
                    for index in range(4):
                        xx=a+1.15+index*2.2
                        box('Head toilet',xx-.32,xx+.32,y(-11.6),y(-10.95),z,z+.53,mesh=toilet)
                        box('Shower fitting',xx-.16,xx+.16,y(-6.0),y(-5.8),z+1.95,z+2.22,mesh=shower)
                        box('Head stall partition',xx+.75,xx+.85,y(-11.8),y(-9.6),z,z+2.1)
                    box('Head washbasin',x+2.15,x+3.85,y(-3.22),y(-2.75),z,z+.9,mesh=sink)
                    light(x,y(-7),z+3.35)
                else:
                    box('Service space frontage',a,b,y(-2.17),y(-2.33),z,z+3.6)
            light(x,side*center,z+3.35)
            capacity += number
        folder = base_folder
        lo,hi=sorted((y(-12),y(12)))
        open0,open1=sorted((y(-2.25),y(2.25)))
        portal('Berthing wing entrance',end,lo,hi,open0,open1,z)
        sign(f'DECK {deck:02d}  /  {direction.upper()} ENLISTED BERTHING',end-.13,side*center,z+2.9,180)
        return end

    def lift_stops(deck):
        return [x for x,decks in ((10.,(6,7)),(15.,(5,6))) if deck in decks]


    def review_lift(x,side,lower,upper):
        center = side*31.90
        y = lambda value: center+side*value
        lift = spawn(unreal.OrionIslandElevator,'Enlisted personnel lift',x,center,lower-.10,-side*90)
        lift.set_editor_property('travel_centimeters',100*(upper-lower))
        lift.set_editor_property('speed_centimeters',380.)
        for name,location,scale,material in (
            ('platform',(0,0,0),(4.03,3.28,.20),floor),
            ('lower_gate',(200,0,65),(.10,3.4,1.1),wall),
            ('upper_gate',(200,0,100*(upper-lower)+65),(.10,3.4,1.1),wall),
            ('cabin_door_port',(184,-123,140),(.065,.8,2.6),wall),
            ('cabin_door_starboard',(184,123,140),(.065,.8,2.6),wall),
        ):
            component = lift.get_editor_property(name)
            component.set_static_mesh(cube)
            component.set_material(0,material)
            component.set_relative_scale3d(unreal.Vector(*scale))
            component.set_relative_location(unreal.Vector(*location),False,True)
        for edge in (-1.72,1.72):
            box('Lift shaft side wall',x+edge-.08,x+edge+.08,y(-2),y(2.06),lower,upper+3.58)
        box('Lift shaft rear wall',x-1.8,x+1.8,y(2.),y(2.16),lower,upper+3.58)
        box('Lift shaft door lintel',x-1.8,x+1.8,y(-2.06),y(-1.9),lower+2.55,upper)
        box('Lift shaft top lintel',x-1.8,x+1.8,y(-2.06),y(-1.9),upper+2.55,upper+3.58)
        box('Lift shaft roof',x-1.8,x+1.8,y(-2.06),y(2.16),upper+3.58,upper+3.78,floor)
        for z in (lower,upper):
            sign('PERSONNEL LIFT',x,side*29.84,z+2.88,-side*90)


    for deck,z in ((5,72.),(6,51.),(7,38.)):
        for side in (-1,1):
            end=wing(deck,z,side,-60. if deck==6 else -90.,27.8,13.5,[20]*5,31 if side<0 else 36)
            limit=624.22 if deck==7 else 619.
            y0,y1=sorted((side*25.65,side*29.9))
            bound0,bound1=sorted((side*(7.5 if deck==7 else 22.),side*(66. if deck==7 else 30.)))
            portal('Stair approach passage',limit if deck==7 else 618.92,bound0,bound1,y0,y1,z)
            corridor('Aft stair connector',end,limit,y0,y1,z)
            inside = side*25.65
            outside = side*29.90
            box('Stair connector inboard bulkhead',end,40.,inside-.08,inside+.08,z,z+3.58)
            box('Stair connector inboard bulkhead',45.,590.,inside-.08,inside+.08,z,z+3.58)
            box('Stair connector inboard bulkhead',595.,limit,inside-.08,inside+.08,z,z+3.58)
            start=end
            openings=[(x-1.64,x+1.64) for x in lift_stops(deck)]+[(28.10,36.07),(312.10,320.07)]
            for a,b in openings:
                box('Stair connector outboard bulkhead',start,a,outside-.08,outside+.08,z,z+3.58)
                start=b
            box('Stair connector outboard bulkhead',start,limit,outside-.08,outside+.08,z,z+3.58)
            for x in range(20,620,20):
                light(x,side*27.8,z+3.35)
            sign('STAIRS TO ADJACENT DECKS',limit-.15,side*27.8,z+3.0,180)

    folder=FOLDER+'/Personnel lifts'
    for side in (-1,1):
        review_lift(10.,side,38.,51.)
        review_lift(15.,side,51.,72.)

    # Copy the proven Fenris switchback module at midships and by the new wings.
    folder=FOLDER+'/Additional switchbacks'
    stair_parts = ('Fenris stair tread','stair riser collision','four metre turn landing',
                   'turn landing front guard','stair enclosure inboard wall',
                   'stair enclosure inboard base wall','stair enclosure outboard wall',
                   'stair enclosure outboard base wall','stair enclosure aft wall',
                   'stair enclosure forward wall','stair enclosure roof',
                   'stair dividing wall','Deck 6 arrival landing','Deck 5 arrival landing')
    template = [a for a in actors.get_all_level_actors() if str(a.get_folder_path())=='Orion Deck 5 and 6'
                and a.get_actor_label().endswith(stair_parts)]
    assert len(template)>700,len(template)
    for offset in (-607.,-323.):
        for original in template:
            p = original.get_actor_location()
            actor = spawn(unreal.StaticMeshActor,original.get_actor_label(),p.x/100+offset,p.y/100,p.z/100)
            actor.set_actor_scale3d(original.get_actor_scale3d())
            source = original.get_component_by_class(unreal.StaticMeshComponent)
            mesh = actor.get_component_by_class(unreal.StaticMeshComponent)
            mesh.set_static_mesh(source.get_editor_property('static_mesh'))
            for index,material in enumerate(source.get_materials()):
                mesh.set_material(index,material)
            mesh.set_collision_profile_name(source.get_collision_profile_name())
            if 'stair riser collision' in original.get_actor_label():
                actor.set_actor_hidden_in_game(True)
        for side in (-1,1):
            for deck,z in ((7,38.),(6,51.),(5,72.)):
                b = 635.13+offset
                e = 643.07+offset
                corridor('Switchback link',b,e,side*29.86,side*(34. if deck==7 else 30.),z)
                sign(f'DECK {deck:02d}  /  SWITCHBACK STAIRS',639.13+offset,side*29.65,z+2.85,-side*90)
                light(639.13+offset,side*31.5,z+3.35)

    cross_passage(40.,45.,'Aft cross passage')
    cross_passage(590.,595.,'Forward cross passage')
    officers_cross_passage()

    end=wing(11,deck11,-1,350.,54.75,13.5,[20]*9+[10],41)
    # An enclosed dogleg avoids extending the branch through the officers' rooms.
    corridor('Deck 11 transverse passage',end,487.0,-57.,-17.75,deck11)
    box('Deck 11 transverse outer wall',end,487.08,-57.08,-56.92,deck11,deck11+3.58)
    box('Deck 11 transverse upper wall',end,487.08,-17.83,-17.67,deck11,deck11+3.58)
    box('Deck 11 transverse inboard wall',end-.08,end+.08,-52.5,-17.75,deck11,deck11+3.58)
    portal('Deck 11 officer corridor junction',487.,-57.,-17.75,-22.2,-17.85,deck11)
    for y in (-54.75,-43.0,-32.0,-20.):
        light(486.,y,deck11+3.35)
    # Open the aft mess into the existing Deck 11 port accommodation and stair corridor.
    portal('Deck 11 officers mess crossover',620.09,-51.,-3.,-12.9,-9.1,deck11)
    portal('Deck 11 ops mezzanine crossover',635.91,-3.03,3.03,-1.45,1.45,deck11)
    sign('STAIRS AND OPS MEZZANINE',618.8,-11.,deck11+3.0,180)
    assert capacity==790,capacity
    assert levels.save_current_level()
    unreal.log(f'ORION_ENLISTED_BLOCKOUT_SAVED berths={capacity}')
