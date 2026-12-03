"""Carry Orion's deck palette through the Deck 5–11 frame crossings."""
from pathlib import Path
import math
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
folder='Orion frame corridor markings'
header=folder+'/Headers'
assert not any(str(a.get_folder_path()).startswith(folder) for a in scene)
cube=unreal.load_asset('/Engine/BasicShapes/Cube')
tile=unreal.load_asset('/Game/Models/Orion/Decks/M_OrionGrayFloor_1m')
trim=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
ink=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideNormal')
steel=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
palette={deck:unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBand'+color)
         for deck,color in enumerate(('Green','Green','Yellow','Yellow','Orange','Orange','Red'),5)}
assert all((cube,tile,trim,ink,steel,*palette.values()))
heights=dict(zip(range(5,12),(7200,5100,3800,2825,1830,185.8252861,-234.1747139)))
batches={}

def spawn(cls,label,pos,yaw=0,group=folder):
    a=actors.spawn_actor_from_class(cls,unreal.Vector(*pos),unreal.Rotator(yaw=yaw))
    a.set_actor_label(label)
    a.set_folder_path(unreal.Name(group))
    return a

def box(mat,pos,size,yaw=0):
    batches.setdefault(mat.get_path_name(),[]).append(
        unreal.Transform(location=unreal.Vector(*pos),rotation=unreal.Rotator(yaw=yaw),
                         scale=unreal.Vector(*(v/100 for v in size))))

def wall_box(label,pos,size):
    a=spawn(unreal.StaticMeshActor,label,pos)
    a.set_actor_scale3d(unreal.Vector(*(v/100 for v in size)))
    c=a.static_mesh_component
    c.set_static_mesh(cube)
    c.set_material(0,steel)
    c.set_collision_profile_name('BlockAll')

def stripe(mat,x0,y0,x1,y1,z):
    d=math.hypot(x1-x0,y1-y0)
    if d>.01:
        box(mat,((x0+x1)/2,(y0+y1)/2,z+.18),(d,8,.15),
            math.degrees(math.atan2(y1-y0,x1-x0)))

def plate(label,x,y,z,yaw,width=154,kind=None):
    angle=math.radians(yaw)
    normal=(math.cos(angle),math.sin(angle))
    tangent=(normal[1],-normal[0])
    def pos(offset,height,depth):
        return (x+tangent[0]*offset+normal[0]*depth,
                y+tangent[1]*offset+normal[1]*depth,z+height)
    box(trim,(x,y,z),(4,width,36),yaw)
    a=spawn(unreal.TextRenderActor,'Frame access header text',pos(-9 if kind else 0,0,2.7),yaw,header)
    t=a.text_render
    t.set_text(label)
    t.set_world_size(13)
    t.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    t.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
    c=width/2-15
    def mark(u,v,w,h):
        box(ink,pos(c+u,v,3),(1,w,h),yaw)
    if kind=='stairs':
        for i in range(4):
            mark(-8+5*i,-5+2*i,5,4+4*i)
    if kind=='lift':
        for u in (-8,8):
            mark(u,0,2,18)
        for v in (-8,8):
            mark(0,v,15,2)
        mark(0,0,1,14)
        for u in (-4,4):
            mark(u,1,2,7)

routes={}
for a in scene:
    if a.get_editor_property('hidden'):
        continue
    name=a.get_actor_label()
    group=str(a.get_folder_path())
    matched=re.fullmatch(r'D(\d\d)-F(\d\d) transverse wall',name)
    if matched and group.startswith('Orion full transverse passages/Deck '):
        deck,frame=map(int,matched.groups())
        c,e=a.get_actor_bounds(False)
        routes.setdefault((deck,frame),set()).add(round(c.x))
    if (isinstance(a,unreal.StaticMeshActor) and
            re.search(r'(corridor|connector|approach|walkway).*(floor|deck)$',name,re.I)):
        c,e=a.get_actor_bounds(False)
        if e.z<40 and e.x>100 and e.y>50 and any(abs(c.z+e.z-z)<1.5 for n,z in heights.items() if n<11):
            a.static_mesh_component.set_material(0,tile)

for deck in range(5,12):
    z=heights[deck]
    for frame in range(1,11):
        edges=routes.get((deck,frame))
        if edges:
            x=(min(edges)+max(edges))/2
        elif deck==11:
            x=(55000,45000,32900,22000,7300,-3900,-11000,-44000,-48000,-65000)[frame-1]
        else:
            raise RuntimeError(f'Missing Deck {deck} Frame {frame}')
        half=208 if deck==11 and frame not in (7,8) else 248
        distance=2100 if deck==11 and frame not in (7,8) else 2760
        for dx in (-half,half):
            if deck==11:
                for side in (-1,1):
                    stripe(palette[deck],x+dx,side*247,x+dx,side*distance,z)
            else:
                stripe(palette[deck],x+dx,-distance,x+dx,distance,z)
        if deck<11:
            # Mount both side codes on the face of a frame wall, above eye level.
            for side,code in ((-1,'P'),(1,'S')):
                plate(f'D{deck:02d}-F{frame:02d}-{code}',x-299,side*458,z+250,0)

    if deck<11:
        for side in (-1,1):
            # The paired freight lifts really stop at every deck in this range.
            for dx in (-125,125):
                stripe(palette[deck],11600+dx,0,11600+dx,side*3720,z)
            plate('FREIGHT LIFT',11600,side*3790,z+272,-side*90,190,'lift')
        plate('BRIDGE LIFT',11991,500,z+255,180,174,'lift')

stairs={5:(63900,3000),6:(63900,3000),7:(63257,2850),
        8:(62970,5720),9:(62640,5850),10:(63115,6220)}
for deck,(x,y) in stairs.items():
    for side in (-1,1):
        plate('STAIRS',x,side*y,heights[deck]+267,180,150,'stairs')

# Keep the two aftmost upper frames linked by short, mirrored side passages.
# The existing welded floor supplies the walking surface throughout.
for deck in range(5,11):
    z=heights[deck]
    for side in (-1,1):
        for offset in (2450,2950):
            wall_box('Aft frame link wall',(-56500,side*offset,z+172.5),(16400,16,345))
            face=offset+(10 if offset==2450 else -10)
            box(palette[deck],(-56500,side*face,z+102),(16400,1,8))
        box(trim,(-56500,side*2700,z+350),(16400,516,12))
        for y in (2500,2900):
            stripe(palette[deck],-64700,side*y,-48300,side*y,z)
        for x in range(-64400,-48300,1050):
            a=spawn(unreal.PointLight,'Aft frame link fixture',(x,side*2700,z+292))
            c=a.get_component_by_class(unreal.PointLightComponent)
            c.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
            c.set_intensity(1380)
            c.set_attenuation_radius(1050)
            c.set_cast_shadows(False)

# Open the mouths where each aft link meets the two existing transverse walls.
for a in actors.get_all_level_actors():
    group=str(a.get_folder_path())
    matched=re.fullmatch(r'D(0[5-9]|10)-F(09|10) transverse wall', a.get_actor_label())
    if not matched or not group.startswith('Orion full transverse passages/Deck '):
        continue
    c,e=a.get_actor_bounds(False)
    frame=int(matched.group(2))
    target=-48308 if frame==9 else -64692
    if abs(c.x-target)>1:
        continue
    side=-1 if c.y<0 else 1
    # The link's inboard face is 2458 cm from the centerline.
    y0,y1=sorted((side*300,side*2458))
    a.set_actor_scale3d(unreal.Vector(2*e.x/100,(y1-y0)/100,2*e.z/100))
    a.set_actor_location(unreal.Vector(c.x,(y0+y1)/2,c.z),False,True)

for a in actors.get_all_level_actors():
    group=str(a.get_folder_path())
    if not isinstance(a,unreal.OrionLaunchFloorPanels) or not group.startswith('Orion full transverse passages/Deck '):
        continue
    if not (5<=int(group.rsplit(' ',1)[1])<=10):
        continue
    c=a.get_editor_property('panels')
    for i in range(c.get_instance_count()):
        t=c.get_instance_transform(i,True)
        p=t.translation
        scale=t.scale3d
        if min(abs(p.x+48298),abs(p.x+64702))>2 or abs(abs(p.y)-1550)>1 or abs(scale.y-25)>0.01:
            continue
        t.translation=unreal.Vector(p.x,math.copysign(1379,p.y),p.z)
        t.scale3d=unreal.Vector(scale.x,21.58,scale.z)
        assert c.update_instance_transform(i,t,True,True,True)

for path,transforms in batches.items():
    a=spawn(unreal.OrionLaunchFloorPanels,'Frame finish instances',(0,0,0))
    a.set_editor_property('tags',[unreal.Name('OrionDeckBand')])
    c=a.get_editor_property('panels')
    c.set_static_mesh(cube)
    c.set_material(0,unreal.load_asset(path))
    c.set_collision_profile_name('NoCollision')
    c.set_cast_shadow(False)
    c.add_instances(transforms,False)

assert levels.save_current_level()
export_layout(start)
unreal.log('ORION_UPPER_FRAME_MARKINGS_BAKED')
unreal.SystemLibrary.quit_editor()
