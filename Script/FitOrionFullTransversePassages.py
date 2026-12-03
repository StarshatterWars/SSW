"""Fit the mirrored port-to-starboard passages to the welded accommodation decks."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
folder = 'Orion full transverse passages'
glazing = 'Orion mezzanine catwalk glazing'
for a in scene:
    if str(a.get_folder_path()).startswith((folder, glazing)):
        assert actors.destroy_actor(a)
scene = actors.get_all_level_actors()
decor = {}

cube = unreal.load_asset('/Engine/BasicShapes/Cube')
wall = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
ceiling = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
glass = unreal.load_asset('/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass')
assert all((cube, wall, ceiling, glass))

def spawn(cls, label, position, group, yaw=0):
    a = actors.spawn_actor_from_class(cls, unreal.Vector(*position), unreal.Rotator(yaw=yaw))
    assert a, label
    a.set_actor_label(label)
    a.set_folder_path(unreal.Name(group))
    return a

def block(label, x0, x1, y0, y1, z0, z1, material, group, collision=True):
    if x1-x0 < .1 or y1-y0 < .1 or z1-z0 < .1:
        return
    position = unreal.Vector((x0+x1)/2,(y0+y1)/2,(z0+z1)/2)
    scale = unreal.Vector((x1-x0)/100,(y1-y0)/100,(z1-z0)/100)
    if not collision and group.startswith(folder):
        key = (group, material.get_path_name())
        decor.setdefault(key, []).append(unreal.Transform(location=position, scale=scale))
        return
    a = spawn(unreal.StaticMeshActor,label,(position.x,position.y,position.z),group)
    a.set_actor_scale3d(unreal.Vector((x1-x0)/100,(y1-y0)/100,(z1-z0)/100))
    c = a.static_mesh_component
    c.set_static_mesh(cube)
    c.set_material(0, material)
    c.set_collision_profile_name('BlockAll' if collision else 'NoCollision')

def light(label, x, y, z, group):
    a = spawn(unreal.PointLight, label, (x,y,z), group)
    c = a.get_component_by_class(unreal.PointLightComponent)
    c.set_editor_property('intensity_units', unreal.LightUnits.LUMENS)
    c.set_intensity(1450)
    c.set_attenuation_radius(1050)
    c.set_cast_shadows(False)

def split_wall(actor, openings):
    c,e = actor.get_actor_bounds(False)
    s = actor.static_mesh_component
    assert s.static_mesh == cube or actor.get_actor_label() == "Matte interior wall panel", actor.get_actor_label()
    intervals = [(c.x-e.x,c.x+e.x)]
    for lo,hi in sorted(openings):
        intervals = [(a,b) for left,right in intervals
                     for a,b in ((left,min(right,lo)),(max(left,hi),right)) if b-a>.1]
    for left,right in intervals:
        block(actor.get_actor_label(),left,right,c.y-e.y,c.y+e.y,c.z-e.z,c.z+e.z,
              s.get_material(0),str(actor.get_folder_path()),s.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION)
    assert actors.destroy_actor(actor)

# Reinstate the glazing along the six-tile approach.
floor = -234.1747139
for a in scene:
    if str(a.get_folder_path()) != 'Orion Deck 11 straight entrance':
        continue
    if a.get_actor_label() not in ('Deck 11 matte corridor wall','Deck 11 red stripe'):
        continue
    c,e = a.get_actor_bounds(False)
    if c.x-e.x < 69500 and c.x+e.x > 66500:
        split_wall(a, [(66500,69500)])

for side in (-1,1):
    lo,hi = sorted((side*300,side*310))
    for x in range(66500,69500,600):
        block('Aft walkway glass',x,x+600,lo,hi,floor,floor+350,glass,glazing)
    lo,hi = sorted((side*298,side*312))
    for x in range(66500,69501,600):
        block('Aft walkway glazing mullion',x-6,x+6,lo,hi,floor,floor+350,ceiling,glazing,False)
    for z0,z1 in ((floor,floor+8),(floor+342,floor+350)):
        block('Aft walkway glazing rail',66500,69500,lo,hi,z0,z1,ceiling,glazing,False)

# Frame numbers follow Deck 11, increasing aft. Where the welded slab is
# interrupted, use the nearest supported crossing or the existing lift branch.
frame_x = (550,450,329,220,73,-39,-170,-325,-480,-650)
specs = {
    5:(7200,'Green',{6:-19}), 6:(5100,'Green',{6:-64}),
    7:(3800,'Yellow',{6:-19}), 8:(2825,'Yellow',{}),
    9:(1830,'Orange',{}), 10:(185.8252861,'Orange',{1:572,7:-110,8:-440}),
    11:(floor,'Red',{7:-110,8:-440}),
}
mountable = {'Officers mess annex side wall','Crew mess annex side wall','Stair connector inboard bulkhead',
             'Stair connector inboard bulkhead / transverse return'}
for deck,(z,color,adjustments) in specs.items():
    band = unreal.load_asset(f'/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBand{color}')
    group = f'{folder}/Deck {deck:02d}'
    routes = [(number,adjustments.get(number,x)) for number,x in enumerate(frame_x,1)]
    routes = [(number,x*100) for number,x in routes if deck != 11 or number in adjustments]
    candidates = [a for a in actors.get_all_level_actors() if isinstance(a,unreal.StaticMeshActor)]
    for a in candidates:
        label = a.get_actor_label()
        source_group = str(a.get_folder_path())
        legacy_d11 = deck == 11 and (
            (source_group == 'Orion live Deck 11 crossovers'
             and label in ('Matte corridor wall','Deck color band','Officers mess inboard wall'))
            or (source_group in ('Orion live Deck 11 crossovers fitted portals','Orion officer area interior panels')
                and label in ('Relocated room adjacent wall','Matte interior wall panel'))
        )
        if label not in mountable and not legacy_d11:
            continue
        c,e = a.get_actor_bounds(False)
        if (abs(c.y)>2800 or (not legacy_d11 and abs(c.z-e.z-z)>5)
                or a.get_editor_property('hidden')):
            continue
        openings = [(x-300,x+300) for _,x in routes if c.x-e.x<x+300 and c.x+e.x>x-300]
        if openings:
            split_wall(a,openings)
    for number,x in routes:
        code = f'D{deck:02d}-F{number:02d}'
        for edge in (-1,1):
            x0,x1 = sorted((x+edge*300,x+edge*316))
            stripe0,stripe1 = sorted((x+edge*298,x+edge*299))
            for side in (-1,1):
                y0,y1 = sorted((side*300,side*2800))
                block(f'{code} transverse wall',x0,x1,y0,y1,z,z+345,wall,group)
                block(f'{code} transverse stripe',stripe0,stripe1,y0,y1,z+98,z+106,band,group,False)
        for side in (-1,1):
            y0,y1=sorted((side*316,side*2800))
            block(f'{code} transverse deckhead',x-316,x+316,y0,y1,z+345,z+355,ceiling,group,False)
        for y in (-2200,-1100,1100,2200):
            block(f'{code} ceiling fixture',x-12,x+12,y-70,y+70,z+332,z+343,wall,group,False)
            light(f'{code} transverse light',x,y,z+310,group)

# Keep the existing frame signs with their rerouted Deck 11 branches.
for a in actors.get_all_level_actors():
    if str(a.get_folder_path()) != 'Orion Deck 11 finished spine':
        continue
    if a.get_actor_label() not in ('Center frame sign housing','Crossover wayfinder housing',
                                   'D11-F07-C','D11-F07-P','D11-F07-S',
                                   'D11-F08-C','D11-F08-P','D11-F08-S'):
        continue
    x = a.get_actor_location().x
    for old,new in ((-17000,-11000),(-32500,-44000)):
        if abs(x-old)<10:
            a.add_actor_world_offset(unreal.Vector(new-old,0,0),False,True)
            break

# Seal both sides of the two superseded Deck 11 portals at the transfer void.
for x in (-32500,-17000):
    for side in (-1,1):
        y0,y1=sorted((side*300,side*316))
        block('Fighter transfer separation bulkhead',x-240,x+240,y0,y1,
              floor,floor+265,wall,folder+'/Deck 11')
        y0,y1=sorted((side*298,side*299))
        red=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandRed')
        block('Fighter transfer separation stripe',x-240,x+240,y0,y1,
              floor+98,floor+106,red,folder+'/Deck 11',False)

for (group,material_path),transforms in decor.items():
    a=spawn(unreal.OrionLaunchFloorPanels,'Transverse finishes',(0,0,0),group)
    a.set_editor_property('tags',[unreal.Name('OrionDeckBand')])
    c=a.get_editor_property('panels')
    c.set_static_mesh(cube)
    c.set_material(0,unreal.load_asset(material_path))
    c.set_collision_profile_name('NoCollision')
    c.set_cast_shadow(False)
    c.add_instances(transforms,False)

assert levels.save_current_level()
export_layout(start)
unreal.log('ORION_TRANSVERSE_PASSAGES_AND_GLASS_BAKED')
unreal.SystemLibrary.quit_editor()
