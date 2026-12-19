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
cube = '/Engine/BasicShapes/Cube'
steel = '/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel'
dark = '/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal'
lens = '/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens'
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
    box(x,y,z,w,d,62,dark)
    box(x,y,z+103,w,d,7)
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
# D10 entry and U-shaped inspection gallery. A clear 3 m between rails.
box(-83300,0,D-18,2600,400,18)
box(-82500,1250,D-18,400,2100,18)
box(-88100,2500,D-18,11600,400,18)
box(-93700,0,D-18,400,4600,18)
box(-88100,-2500,D-18,11600,400,18)
rail(-93900,0,D,10,5400)
rail(-93500,0,D,10,4600)
for s in (-1,1):
    rail(-88100,s*2700,D,11600,10)
    rail(-82300,s*2500,D,10,400)
rail(-88100,2300,D,10800,10)
rail(-87900,-2300,D,11200,10)
rail(-82700,1250,D,10,2100)
rail(-82300,1250,D,10,2100)
rail(-83650,200,D,1900,10)
rail(-82150,200,D,300,10)
rail(-83150,-200,D,2300,10)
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
rail(-84600,-2700,-5500,12,3600)
rail(-84300,-4900,-5500,600,12)
rail(-84300,-4500,-5500,600,12)
box(-85000,-4700,-5500,18,400,320)
rail(-84800,-200,-5500,400,10)
box(-84800,-2550,-5180,400,4700,18,dark)
for y in range(-4650,-200,650):
    light(-84800,y,-5230)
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
    if i%2==0:
        light(x,-700,z+265,1900,840)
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
    for edge in (-245,245):
        put(cube,-83850,y+edge,z+h/2,length,10,105,mat=dark,solid=True,pitch=pitch)
        put(cube,-83850,y+edge,z+h/2+100,length,12,8,mat=steel,pitch=pitch)

# Four vertical drive stacks with service cradles and overhead plasma runs.
for i,x in enumerate((-92000,-89800,-87600,-85400)):
    for side in (-1,1):
        y=side*1350
        box(x,y,-2400,1040,1080,140,dark)
        put(plant+'ReactorEngine',x,y,-2260,900,900,3390,90*side)
        box(x,y,-2260,675,675,145,dark,True)
        put(plasma+'LIGHT_CELL_2',x,y,1130,750,750,580)
        put(plant+'Big_Pipe_A',x,0,1720,230,3300,230)
        put(generator+str(3+i%2),x,side*2140,-2400,510,330,355,180 if side<0 else 0,solid=True)
        for z in (-2040,-800,600,1530):
            box(x,y,z,965,965,62,steel,False)
            box(x,side*1834,z+18,800,5,14,lens,False)
        put(plasma+'PIPE_1',x,side*3020,1290,115,2200,115,90)
        put(plant+'Pipe_Case_1',x,side*3020,1210,270,42,270,90)
        put(plasma+'GR_LIGHT_CABLE',x,side*3100,775,1500,130,85)
        put(plasma+'POWER_CABLE',x,side*3060,-520,1500,150,90)
        put(plasma+'BATTERY',x-640,side*2950,-2400,390,135,130,solid=True)
        put(plasma+'CAPACITY',x+640,side*2950,-2400,375,330,300,solid=True)
        put(plasma+'GENERATOR_2',x,side*2830,-2400,365,360,380,180 if side>0 else 0,solid=True)
        light(x,y,840,8500,1880)
        light(x,y,-1410,9500,1930)
        box(x,side*3040,-2400,96,125,4800,dark)
    light(x,0,-1840,5200,1400)
for x in range(-93500,-82100,750):
    for s in (-1,1):
        box(x,s*2500,D+365,415,88,16,dark,False)
        box(x,s*2500,D+360,370,60,6,lens,False)
        box(x,s*2920,D+365,35,910,24,steel,False)
        light(x,s*2500,D+315,4100,1010)
for y in range(-1900,2200,720):
    light(-93700,y,D+300,3650,930)
for x,y in [(-82300,0),(-83900,0),(-82400,1200)]:
    light(x,y,D+290,3200,930)
for y in (-1600,1600):
    put(plasma+'CONTROL_DESK',-94150,y,-2400,400,178,210,-90,solid=True)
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
for (path,mat,solid),ts in batches.items():
    m=asset(path)
    if installed:
        assert any(get(g,'mesh')==m and len(get(g,'transforms'))==len(ts) and
                   (get(g,'transforms')[0].translation-ts[0].translation).length()<.1
                   for g in groups),(path,mat,len(ts))
    else:
        g=u.OrionLaunchMeshGroup()
        g.set_editor_properties(dict(mesh=m,materials=[asset(mat)] if mat else [],walk_collision=solid,transforms=ts,chase_row=-1))
        groups.append(g)
if write and not installed:
    layout.set_editor_properties(dict(mesh_groups=groups,lights=lights,interior_signs=labels,terminals=boards))
    assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
u.log('ORION_ENGINEERING validated boards='+str(counts)+' installed='+str(installed)+' write='+str(write))
