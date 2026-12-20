"""Bake once into the Phase 7 Orion layout. Reruns validate the saved layout."""
from pathlib import Path
import json, math
import unreal as u

root = Path(u.Paths.project_dir())
layout = u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
def get(o, k):
    return o.get_editor_property(k)

V = u.Vector
groups = list(get(layout, 'mesh_groups'))
labels = list(get(layout, 'interior_signs'))
lights = list(get(layout, 'lights'))
boards = list(get(layout, 'terminals'))
sites = json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionDutyFacilities.json').read_text())
write = '-FitEngineering' in u.SystemLibrary.get_command_line().split()
installed = any(str(get(t,'panel_id')).startswith('DIR-') for t in boards)
refresh = installed and '-RefreshEngineering' in u.SystemLibrary.get_command_line().split()
if refresh:
    # Only replace this generator's contiguous batch, preserving other refits.
    reactor=next(i for i,g in enumerate(groups) if get(g,'mesh') and get(g,'mesh').get_name()=='SM_ReactorEngine')
    start=reactor
    while start and get(groups[start-1],'mesh') and get(groups[start-1],'mesh').get_name()=='Cube':
        start-=1
    end=reactor+12
    assert reactor-start in (4,5,10), (start,reactor)
    expected={'SM_ReactorEngine','SM_LIGHT_CELL_2','SM_Big_Pipe_A','SM_Generator_3','SM_Generator_4',
              'SM_PIPE_1','SM_Pipe_Case_1','SM_GR_LIGHT_CABLE','SM_POWER_CABLE','SM_BATTERY',
              'SM_CAPACITY','SM_GENERATOR_2','SM_CONTROL_DESK'}
    names={get(g,'mesh').get_name() for g in groups[reactor:end+1]}
    assert names==expected,(names,reactor,start,end)
    assert len(get(groups[reactor],'transforms'))==8
    # The same three meshes are reused with separate collision policies.
    # Retire only previous gallery batches within our own machinery volume.
    tail=('SM_CONTROL_DESK','SM_BATTERY','SM_CAPACITY')
    def gallery_tail(index):
        return index+3<=len(groups) and all(
            get(groups[index+j],'mesh') and get(groups[index+j],'mesh').get_name()==name
            and all(-94500<t.translation.x<-82000 for t in get(groups[index+j],'transforms'))
            for j,name in enumerate(tail))
    if gallery_tail(end+1):end+=3
    # The rest-room equipment follows the last plant mesh on refreshed layouts.
    if any(str(get(a,'text'))=='ENGINEERING  /  CREW REST' for a in labels):
        for name in ('SM_Sofa_LoveSeat_V008','SM_OrionTableMount','SM_OrionEnlistedTable',
                     'SM_OrionVendingDrinks','SM_OrionVendingRations','SM_OrionCoffeeStation','SM_OrionWasteBin'):
            end+=1
            assert get(groups[end],'mesh').get_name()==name,name
    del groups[start:end+1]
    for index in reversed(range(len(groups)-2)):
        if gallery_tail(index):del groups[index:index+3]
    def generated(a):
        p=get(a,'position')
        return (-94500<p.x<-82000 and abs(p.y)<5000 and -5500<p.z<1500) or (
            -82000<=p.x<=-80600 and abs(p.y+4700)<1 and abs(p.z+5260)<1 and get(a,'intensity')==4200)
    lights=[a for a in lights if not generated(a)]
    labels=[a for a in labels if str(get(a,'text')) not in ('ENGINEERING  /  CREW REST','MAIN ENGINEERING   /   D10','D10   /   COMMAND SPINE','MAIN ENGINEERING  /  SERVICE STAIRS')]
cube = '/Engine/BasicShapes/Cube'
steel = '/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel'
dark = '/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal'
lens = '/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens'
band = '/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBand'
navy = '/Game/Models/Orion/Engineering/M_OrionServiceEnamel'
amber, caution = band+'Orange', band+'Yellow'
plant = '/Game/SciFiResearchCenter/SciFiRefinery/Meshes/SM_'
generator = '/Game/SciFiMegaBundle/UndergroundQuarry/Meshes/Props/SM_Generator_'
plasma = '/Game/CITY_PACK/INTERIORS/GENERATOR_ROOM/MESHES/SM_'
cache, batches = {}, {}
def asset(path):
    if path not in cache:
        cache[path] = u.load_asset(path)
        assert cache[path], path
    return cache[path]

def put(path,x,y,z,w,d,h,yaw=0,mat='',solid=False,pitch=0):
    b=asset(path).get_bounds()
    t=u.Transform(rotation=u.Rotator(yaw=yaw,pitch=pitch),scale=V(w,d,h)/(b.box_extent*2))
    t.translation=V(x,y,z+h/2)-t.transform_location(b.origin)
    batches.setdefault((path,mat,solid),[]).append(t)

def box(x,y,z,w,d,h,mat=steel,solid=True):
    put(cube,x,y,z,w,d,h,mat=mat,solid=solid)

def light(x,y,z,power=2400,radius=770):
    a=u.OrionLaunchLight()
    a.set_editor_properties(dict(position=V(x,y,z),intensity=power,radius=radius))
    lights.append(a)

def sign(text,x,y,z,yaw):
    a=u.OrionInteriorSign()
    a.set_editor_properties(dict(text=u.Text(text),size=14.,transform=u.Transform(location=V(x,y,z),rotation=u.Rotator(yaw=yaw))))
    labels.append(a)

def rail(x,y,z,w,d):
    # Continuous collision within the balustrade, with open sightlines above it.
    box(x,y,z,w,d,62,navy)
    box(x,y,z+103,w,d,7,caution)
    n=math.ceil(max(w,d)/220)
    for i in range(n):
        k=(i+.5)/n-.5
        box(x+k*w,y+k*d,z+62,7,7,41,steel,False)

# Fit an interactive directory on the clear jamb opposite each service cabinet.
for site in sites:
    x,y,z=site['sill_cm']
    s=site['side']
    x-=s*166
    box(x,y-s*13,z+108,128,8,76,dark,False)
    if not installed:
        t=u.OrionTerminalPlacement()
        t.set_editor_properties(dict(transform=u.Transform(location=V(x,y-s*18,z+146),
            rotation=u.Rotator(yaw=s*90),scale=V(.4,.4,.4)),
            screen=u.OrionReadyRoomScreen.WAYFINDING,display_only=False,display_range=1500.,
            panel_id=u.Name('DIR-'+site['id']),wayfinding_pages=[u.Text('DECK %02d   /   ROOM INDEX'%site['deck']),u.Text('SEARCH   /   MAP   /   FRAMES')]))
        boards.append(t)

# The narrow portal jambs take a smaller screen, approached from the spine.
for deck,x,y,z in [(10,-81995,248,331.825),(14,-84982,-4700,-5354)]:
    box(x-2,y,z-26,4,91,52,dark,False)
    if not installed:
        t=u.OrionTerminalPlacement()
        t.set_editor_properties(dict(transform=u.Transform(location=V(x+1,y,z),
            rotation=u.Rotator(yaw=180),scale=V(.28,.28,.28)),
            screen=u.OrionReadyRoomScreen.WAYFINDING,display_only=False,display_range=1500.,
            panel_id=u.Name('DIR-D%02d-ENG'%deck),
            wayfinding_pages=[u.Text('MAIN ENGINEERING'),u.Text('D10 GALLERY / D14 SERVICE')]))
        boards.append(t)

# Retain the location and direction pages on existing junction displays.
D=185.8252861
# Replace the two closing panels, preserving spine side walls and deck height.
removed=0
for group in groups:
    if not get(group,'walk_collision') or get(group,'mesh')!=asset(cube):
        continue
    ts=list(get(group,'transforms'))
    keep=[t for t in ts if not (abs(t.translation.x+82000)<1 and abs(abs(t.translation.y)-150)<1 and abs(t.translation.z-353)<2)]
    if len(keep)!=len(ts):
        removed+=len(ts)-len(keep)
        group.set_editor_property('transforms',keep)
assert removed==(0 if installed else 2),removed
# Welded end bulkheads, open to the service gallery through a 4 m portal.
box(-94591,0,-2400,18,6600,4800)
for s in (-1,1):
    box(-88300,s*3291,-2400,12600,18,4800)
    box(-82009,s*1750,-2400,18,3100,4800)
box(-82009,0,-2400,18,400,2400+D-18)
box(-82009,0,D+310,18,400,2400-D-310)
box(-88300,0,2400,12600,6600,18,dark)
# Machinery floor. Leave the service stair throat open.
box(-89600,0,-2418,10000,6600,18)
box(-83300,1550,-2418,2600,3500,18)
box(-82550,-700,-2418,1100,1000,18)
rail(-83100,-700,-2400,10,1000)
rail(-83850,-1200,-2400,1500,10)
rail(-83850,-200,-2400,1500,10)
box(-83300,-2250,-2418,2600,2100,18)
# D10 entry and closed-loop inspection gallery. A clear 3 m between rails.
box(-83300,0,D-18,2600,400,18)
for s in (-1,1):box(-82500,s*1250,D-18,400,2100,18)
box(-88100,2500,D-18,11600,400,18)
box(-93700,0,D-18,400,4600,18)
box(-88100,-2500,D-18,11600,400,18)
rail(-93900,0,D,10,5400)
rail(-93500,0,D,10,4600)
for s in (-1,1):
    rail(-88100,s*2700,D,11600,10)
    rail(-82300,s*2500,D,10,400)
    rail(-88100,s*2300,D,10800,10)
    if s<0:
        rail(-82700,-1250,D,10,2100)
    else:
        for y in (500,2000):rail(-82700,y,D,10,600)
    rail(-82300,s*1250,D,10,2100)
    rail(-82150,s*200,D,300,10)
rail(-83650,200,D,1900,10)
rail(-83500,-200,D,1600,10)
rail(-84600,0,D,10,400)
sign('MAIN ENGINEERING   /   D10',-81998,0,D+349,0)
sign('D10   /   COMMAND SPINE',-82020,0,D+349,180)
# Stair shaft serving the machinery floor and the port D14 service passage.
# Switchbacks share a level landing. The walking surface is a slope under the
# tread nosings, so the camera never rides a succession of small steps.
box(-84500,-4700,-5518,1000,400,18)
box(-84800,-2700,-5518,400,3600,18)
box(-84800,-550,-5518,400,700,18)
rail(-85000,-2550,-5500,12,4700)
rail(-84600,-2850,-5500,12,3300)
rail(-84300,-4900,-5500,600,12)
rail(-84300,-4500,-5500,600,12)
box(-85000,-4700,-5500,18,400,320)
rail(-84800,-200,-5500,400,10)
box(-84800,-2550,-5180,400,4700,18,dark)
# Enclose only the lower service shaft, leaving the engine hall open.
# Keep the west exit clear for the full height of the D14 passage.
box(-83010,-700,-5500,18,1220,3082)
box(-84610,-700,-5162,18,1220,2744)
for side in (-1,1):
    wall_y=-700+side*600
    box(-83810,wall_y,-5500,1600,18,3082)
    for x in (-84350,-84050,-83650,-83350):
        box(x,wall_y-side*24,-5500,24,34,3082,navy,False)
        box(x,wall_y-side*45,-5500,12,12,3082,steel,False)
    for h in range(-5400,-2418,310):
        box(-83810,wall_y-side*40,h,1590,36,16,navy,False)
        box(-83810,wall_y-side*61,h+4,1570,6,6,lens,False)
for h in range(-5230,-2418,620):
    box(-83032,-700,h,28,685,56,dark,False)
    box(-83049,-700,h+9,8,640,34,lens,False)
    if h>-5162:
        box(-84582,-700,h,24,685,56,dark,False)
        box(-84567,-700,h+9,8,640,34,lens,False)
box(-85012,-2350,-5500,18,4300,320)
box(-84588,-2860,-5500,18,3280,320)
box(-84800,-188,-5500,400,18,320)
for y in range(-4650,-200,650):
    box(-84800,y,-5196,245,74,16,dark,False)
    box(-84800,y,-5201,208,52,6,lens,False)
    light(-84800,y,-5250,3950,830)
for x in range(-84100,-80600,650):
    light(x,-4700,-5260,4200,930)
sign('MAIN ENGINEERING  /  SERVICE STAIRS',-84988,-4700,-5250,0)
floors=[-5500+i*310 for i in range(10)]+[-2400+i*(2400+D)/8 for i in range(9)]
for i,z in enumerate(floors):
    left=i%2==0
    x=-84450 if left else -83250
    box(x,-700,z-18,300,1000,18)
    if i not in (0,10):
        rail(x+(-150 if left else 150),-700,z,10,1000)
    if i!=18:
        rail(x,-205,z,300,10)
    rail(x,-1195,z,300,10)
    # Under-landing lights face down onto the next turn. Keep lights away
    # from bulkheads and give each tread a narrow nosing visible on descent.
    light(x,-700,z+248,5900 if i>=10 else 4100,1150 if i>=10 else 970)
    box(x,-700,z-23,110,400,5,dark,False)
    box(x,-700,z-25,80,380,2,lens,False)
    if i==18:
        break
    h=floors[i+1]-z
    y=-950 if left else -450
    pitch=math.degrees(math.atan2(h,900))*(1 if left else -1)
    length=math.hypot(900,h)
    put(cube,-83850,y,z+h/2-18,length,500,18,mat=steel,solid=True,pitch=pitch)
    for j in range(18):
        xx=-84300+25+j*50 if left else -83400-25-j*50
        box(xx,y,z+(j+.5)*h/18-3,48,475,6,dark,False)
        box(xx+(20 if left else -20),y,z+(j+.5)*h/18+3,4,450,1.5,lens,False)
    light(-83850,y,z+h/2+230,3200,810)
    for edge in (-245,245):
        put(cube,-83850,y+edge,z+h/2,length,10,105,mat=navy,solid=True,pitch=pitch)
        put(cube,-83850,y+edge,z+h/2+100,length,12,8,mat=caution,pitch=pitch)

# Four vertical drive stacks with service cradles and overhead plasma runs.
for i,x in enumerate((-92000,-89800,-87600,-85850)):
    for side in (-1,1):
        y=side*1350
        box(x,y,-2400,1040,1080,140,dark)
        put(plant+'ReactorEngine',x,y,-2260,900,900,3390,90*side)
        box(x,y,-2260,675,675,145,dark,True)
        put(plasma+'LIGHT_CELL_2',x,y,1130,750,750,580)
        put(plant+'Big_Pipe_A',x,0,1720,230,3300,230)
        put(generator+str(3+i%2),x,side*2140,-2400,510,330,355,180 if side<0 else 0,solid=True)
        for z in (-2040,-800,600,1530):
            box(x,y,z,965,965,62,navy,False)
            box(x,side*1834,z+18,800,5,14,lens,False)
        put(plasma+'PIPE_1',x,side*3020,1290,115,2200,115,90)
        put(plant+'Pipe_Case_1',x,side*3020,1210,270,42,270,90)
        put(plasma+'GR_LIGHT_CABLE',x,side*3100,775,1500,130,85)
        put(plasma+'POWER_CABLE',x,side*3060,-520,1500,150,90)
        put(plasma+'BATTERY',x-640,side*2950,-2400,390,135,130,solid=True)
        put(plasma+'CAPACITY',x+640,side*2950,-2400,375,330,300,solid=True)
        put(plasma+'GENERATOR_2',x,side*2830,-2400,365,360,380,180 if side>0 else 0,solid=True)
        light(x,side*1990,840,17200,2100)
        light(x,side*2070,-1800,16100,1860)
        box(x,side*3040,-2400,96,125,4800,dark)
        # Inboard cooling risers, valve cabinets and an illuminated maintenance
        # band facing the central aisle. Stay behind the pedestal's inner edge.
        for dx in (-375,375):
            put(plasma+'PIPE_1',x+dx,side*905,-2220,83,83,2770)
            for z in (-2160,-1440,-760,-80,440):
                box(x+dx,side*900,z,112,118,55,amber if dx<0 else navy,False)
        box(x,side*844,-2110,590,54,114,steel,False)
        box(x,side*814,-2085,545,12,47,lens,False)
        put(plasma+'CONTROL_DESK',x,side*915,-2260,450,205,153,180 if side>0 else 0)
        for z in (-1870,-1020,-145):
            light(x,side*470,z,15200,1620)
        for z in (-2275,-1380,-420):
            box(x,side*2280,z,970,62,55,steel,False)
            put(plasma+'POWER_CABLE',x,side*2280,z+53,960,54,51)
    light(x,0,-1740,17800,2280)
    light(x,0,-610,19400,2300)
    light(x,0,510,18500,2300)
for x in range(-93500,-82100,750):
    for s in (-1,1):
        box(x,s*2500,D+365,415,88,16,dark,False)
        box(x,s*2500,D+360,370,60,6,lens,False)
        box(x,s*2920,D+365,35,910,24,steel,False)
        # Wall shoes, triangular bracket and outboard feed trunk.
        # Continuous overhead support rails with visible steel drop rods.
        box(x,s*2500,D+378,42,42,1816,steel,False)
        box(x,s*2500,D+517,750,52,45,steel,False)
        box(x,s*3255,D+276,86,60,156,steel,False)
        put(cube,x,s*2940,D+291,23,654,24,mat=steel,solid=False)
        box(x,s*2620,D+315,26,26,55,steel,False)
        box(x,s*3180,D+310,30,30,58,steel,False)
        light(x,s*2500,D+290,6500,1120)
for y in range(-1900,2200,720):
    light(-93700,y,D+280,5300,1100)
    box(-93700,y,D+365,44,44,1820,steel,False)
    box(-94140,y,D+355,900,38,32,steel,False)
    box(-93700,y,D+350,95,290,16,dark,False)
    box(-93700,y,D+347,74,260,4,lens,False)
for y in (-1740,-960,0,960,1740):
    box(-82500,y,D+365,44,44,1820,steel,False)
    box(-82270,y,D+355,530,38,32,steel,False)
    box(-82500,y,D+350,95,290,16,dark,False)
    box(-82500,y,D+347,74,260,4,lens,False)
    light(-82500,y,D+268,5300,1100)
for x in (-83300,-84150):
    light(x,0,D+260,5100,960)
    box(x,0,D+368,40,40,1820,steel,False)
    box(x,0,D+348,115,330,22,steel,False)
    box(x,0,D+343,87,308,6,lens,False)
for s in (-1,1):
    # Symmetric service trunks, pump skids and control racks. No collision
    # primitives in the player lane. Retain clearance at the centre stairs.
    for x in range(-93000,-82300,1200):
        for z in (745,925,-1020,-1680):
            put(plasma+'PIPE_1',x,s*3100,z,110,1200,110,90)
            box(x,s*3190,z-12,65,210,134,steel,False)
        box(x,s*3190,450,1200,75,85,dark,False)
        put(plasma+'POWER_CABLE',x,s*3060,450,1200,75,65)
        put(plasma+'GR_LIGHT_CABLE',x,s*3120,-1370,1200,85,80)
    for x in (-93300,-90900,-88700,-86760,-84600):
        put(plasma+'GENERATOR_2',x,s*2900,-2400,435,375,430,180 if s>0 else 0,solid=True)
        put(plasma+'CONTROL_DESK',x,s*2580,-2400,360,155,200,180 if s>0 else 0,solid=True)
        light(x,s*2570,-1810,9200,1250)
    for x in (-92300,-90100,-87900,-85850):
        box(x,s*3000,D-22,720,510,22,steel,False)
        put(plasma+'BATTERY',x,s*3040,D,410,180,178,180 if s>0 else 0)
        put(plasma+'CAPACITY',x+277,s*3050,D,118,210,245)
        box(x,s*2930,D+133,380,12,7,lens,False)
    # Columns physically carry the gallery, with straps into each lamp arm.
    for x in (-93500,-90500,-87500,-84500):
        box(x,s*2780,-2400,68,68,2960,steel,False)
        box(x,s*2550,D-60,88,530,42,dark,False)
for x in (-84400,-86600,-88700,-90900,-93300):
    # Cross-light the vertical spaces between machinery banks.
    for z in (-1520,-350,980):
        light(x,0,z,22400,1960)
    # Grazing light on both outer bulkheads, out of reach of the centre aisle.
    for side in (-1,1):
        for z in (-1560,-310):
            light(x,side*2680,z,11500,1520)
light(-84800,0,-2010,7200,1320)
light(-83900,1500,-2020,6500,1340)
light(-83900,-1600,-2020,6500,1340)
for y in (-1600,1600):
    put(plasma+'CONTROL_DESK',-94150,y,-2400,400,178,210,-90,solid=True)
# D10 watch relief room. A 2 m entrance off the 4 m gallery, clear of the
# return stair on the opposite side. Carry the extension on two deep girders.
for y in (845,1655):
    box(-83090,y,D-68,780,46,50,navy,False)
box(-83090,1250,D-18,780,900,18)
box(-83090,1250,D+300,780,900,18,dark)
for y in (809,1691):box(-83090,y,D,780,18,300)
box(-83471,1250,D,18,864,300)
for y in (984,1516):box(-82709,y,D,18,332,300)
box(-82709,1250,D+226,18,200,74)
box(-82698,1250,D+236,4,284,52,navy,False)
sign('ENGINEERING  /  CREW REST',-82695,1250,D+262,0)
for x in (-83280,-82900):
    box(x,1250,D+296,48,390,4,navy,False)
    box(x,1250,D+294,36,374,2,lens,False)
    light(x,1250,D+264,1850,610)
common='/Game/Models/Orion/CommonRooms/SM_Orion'
sofa='/Game/SciFiOrionMarsLivingQuarters/Meshes/FurnitureMeshes/SM_Sofa_LoveSeat_V008'
# Opposing pairs, bolted runners and short tables. Keep the central aisle clear.
for x in (-83325,-83110):
    for y,angle in ((882,0),(1618,180)):
        put(sofa,x,y,D,185,86,91,angle,solid=True)
        for dx in (-74,74):
            box(x+dx,y,D,12,52,2,steel,False)
            box(x+dx,y,D+2,8,34,9,navy,False)
            for dy in (-22,22):box(x+dx,y+dy,D+2,3,3,2,steel,False)
    for y in (1045,1455):
        put(common+'TableMount',x,y,D,55,50,5,solid=True)
        put(common+'EnlistedTable',x,y,D+5,154,66,66,solid=True)
# The display faces local +Y. With +90 yaw it faces aft, into the room.
# The rear of the 72 cm cabinet sits 2 cm off the inside face of the wall.
wall_face=-82718
for kind,y in (('Drinks',934),('Rations',1034)):
    put(common+'Vending'+kind,wall_face-36-2,y,D,92,72,192,90,solid=True)
    m=asset(common+'Vending'+kind)
    t=batches[(common+'Vending'+kind,'',True)][-1]
    center=t.transform_location(m.get_bounds().origin)
    back=t.transform_location(m.get_bounds().origin-V(0,m.get_bounds().box_extent.y,0))
    assert abs(wall_face-back.x-2)<.05 and back.x>center.x and center.y+46<1150
put(common+'CoffeeStation',-82860,1620,D,69,98,176,90,solid=True)
put(common+'WasteBin',-82770,1620,D,52,52,82,solid=True)
# Stable board count, including existing wall wayfinders on the long decks.
counts=[0]*14
for t in boards:
    if get(t,'screen')!=u.OrionReadyRoomScreen.WAYFINDING:
        continue
    key=str(get(t,'panel_id'))
    if key.startswith('DIR-'):
        deck=int(key[5:7])
    elif key[:2].isdigit() and 5<=int(key[:2])<=11:
        deck=int(key[:2])
        t.set_editor_property('display_only',False)
    else:
        continue
    counts[deck-1]+=1
assert min(counts)>=3,counts
# Keep the thirteen plant meshes contiguous after the structural batches.
for (path,mat,solid),ts in sorted(batches.items(),key=lambda item:item[0][0]!=cube):
    m=asset(path)
    if installed and not refresh:
        assert any(get(g,'mesh')==m and len(get(g,'transforms'))==len(ts) and
                   (get(g,'transforms')[0].translation-ts[0].translation).length()<.1
                   for g in groups),(path,mat,len(ts))
    else:
        g=u.OrionLaunchMeshGroup()
        finishes=[asset(mat)] if mat else []
        if path==sofa:
            dest='/Game/Models/Orion/Engineering'
            name='MI_OrionRestLeather'
            parent=m.get_material(1)
            assert parent and 'Sofa' in parent.get_name()
            if u.EditorAssetLibrary.does_asset_exist(dest+'/'+name):
                leather=asset(dest+'/'+name)
            else:
                assert write
                leather=u.AssetToolsHelpers.get_asset_tools().duplicate_asset(name,dest,parent)
            u.MaterialEditingLibrary.set_material_instance_vector_parameter_value(leather,'Color',u.LinearColor(.088,.167,.245,1))
            u.MaterialEditingLibrary.update_material_instance(leather)
            color=u.MaterialEditingLibrary.get_material_instance_vector_parameter_value(leather,'Color')
            assert abs(color.r-.088)<.001 and abs(color.b-.245)<.001,color
            assert u.EditorAssetLibrary.save_loaded_asset(leather,False)
            finishes=[m.get_material(0),leather]
        # Complete only blank donor slots on Orion. Preserve the cell's emissive face.
        fallback={
            plasma+'LIGHT_CELL_2': (None,steel,dark,navy),
            plant+'Big_Pipe_A': (steel,),
            plasma+'PIPE_1': (navy,),
            plant+'Pipe_Case_1': (dark,),
        }.get(path)
        if fallback and not mat:
            assert len(fallback)==len(get(m,'static_materials')),path
            finishes=[m.get_material(i) or asset(fill) for i,fill in enumerate(fallback)]
        g.set_editor_properties(dict(mesh=m,materials=finishes,walk_collision=solid,transforms=ts,chase_row=-1))
        groups.append(g)
if write and (not installed or refresh):
    layout.set_editor_properties(dict(mesh_groups=groups,lights=lights,interior_signs=labels,terminals=boards))
    assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
u.log('ORION_ENGINEERING validated boards='+str(counts)+' installed='+str(installed)+' write='+str(write))
