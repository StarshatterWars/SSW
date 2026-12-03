"""Replace the obsolete Deck 11 stair dogleg with a straight passage."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
          if isinstance(actor,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
folder = 'Orion Deck 11 straight entrance'
scene = actors.get_all_level_actors()
wall, = (actor for actor in scene if actor.get_actor_label() == 'Forward windows / access stair central far bulkhead')
center,extent = wall.get_actor_bounds(False)
original = wall.static_mesh_component
cube = original.static_mesh
matte = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
deck = unreal.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
z = -234.1747139
assert abs(center.x-60528.5)<2 and center.y-extent.y < -300 and center.y+extent.y > 300
retired_stairs = 0
for actor in scene:
    label = actor.get_actor_label()
    if str(actor.get_folder_path()) == folder:
        assert actors.destroy_actor(actor)
    elif (actor != wall and 'access stair central' in label
          and 'crew connecting' not in label):
        actor.set_editor_property('hidden',True)
        actor.set_actor_enable_collision(False)
        retired_stairs += 1
    elif label.startswith(('Bridge lift stair bypass','Bridge lift bypass portal header')):
        actor.set_editor_property('hidden',True)
        actor.set_actor_enable_collision(False)
wall.set_editor_property('hidden',True)
wall.set_actor_enable_collision(False)
assert retired_stairs > 20, retired_stairs


def add_piece(label, x0,x1,y0,y1,z0,z1, material, collision=True):
    assert x1>x0 and y1>y0 and z1>z0, label
    part = actors.spawn_actor_from_class(unreal.StaticMeshActor,
        unreal.Vector((x0+x1)/2,(y0+y1)/2,(z0+z1)/2))
    part.set_actor_label(label)
    part.set_folder_path(unreal.Name(folder))
    part.set_actor_scale3d(unreal.Vector((x1-x0)/100,(y1-y0)/100,(z1-z0)/100))
    part.static_mesh_component.set_static_mesh(cube)
    part.static_mesh_component.set_material(0,material)
    part.static_mesh_component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')


x0,x1 = center.x-extent.x,center.x+extent.x
y0,y1 = center.y-extent.y,center.y+extent.y
z0,z1 = center.z-extent.z,center.z+extent.z
for a,b in ((y0,-300),(300,y1)):
    add_piece('Retained stair bulkhead',x0,x1,a,b,z0,z1,matte)
add_piece('Straight entrance header',x0,x1,-300,300,z+270,z1,matte)
add_piece('Straight entrance lower closure',x0,x1,-300,300,z0,z-.01,matte)
add_piece('Continuous Deck 11 entrance floor',60510,61705,-300,300,z-23,z,deck)
add_piece('Continuous Deck 11 entrance ceiling',60510,61705,-300,300,z+345,z+363,matte,False)
add_piece('Straight entrance starboard wall',60510,61705,300,316,z,z+345,matte)
add_piece('Straight entrance port wall',60510,61705,-316,-300,z,z+345,matte)
add_piece('Former bypass portal closure',61825,61987,-320,-300,z,z+345,matte)

# Cap the two upper stops left by the removed stair so their approach cannot lead into the shaft.
for stop in (1830.,2825.):
    add_piece('Former stair shaft floor cap',60518,61775,-331,331,stop-24,stop,deck)
    add_piece('Former stair stop closure',61757,61775,-331,331,stop,stop+328,matte)

# Replace the old approach from the first new crossover to the forward lift guard.
# Keep the front lift and clip shared bulkheads around the six-metre opening.
front, aft = 69743., 57000.
old_levels = ('crew passage','crew connector','crew connecting','crew rooms forward',
              'aft walkway','aft door','habitation crossover','original crew connector',
              'deck 11 bridge lift connector','deck 11 connector starboard wall',
              'deck 11 connector port wall','officers-area transverse passage',
              'plain aft bulkhead return','deck 11 ops mezzanine crossover','straight entrance','officers mess retained inboard wall')
old_rooms = ('galley','pilot berths','medbay','crew services','crew locator')
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == folder:
        continue
    label = actor.get_actor_label().lower()
    point = actor.get_actor_location()
    if isinstance(actor,unreal.OrionLiftActor):
        if str(actor.get_folder_path()) == 'Orion accommodations lifts':
            continue
        stops = actor.get_editor_property('stops')
        kept = [stop for stop in stops if stop.get_editor_property('deck') != 11]
        if len(kept) != len(stops):
            assert len(kept)>=2
            lift_base = kept[0].get_editor_property('height')
            if lift_base > 0:
                actor.set_actor_location(point+unreal.Vector(0,0,lift_base),False,True)
                actor.set_editor_property('travel_centimeters',
                    actor.get_editor_property('travel_centimeters')-lift_base)
                gate = actor.get_editor_property('upper_gate')
                location = gate.get_editor_property('relative_location')
                location.z -= lift_base
                gate.set_editor_property('relative_location',location)
                for stop in kept:
                    stop.set_editor_property('height', stop.get_editor_property('height')-lift_base)
            actor.set_editor_property('stops',kept)
        continue
    if not aft <= point.x <= front or not z-30 <= point.z <= z+450:
        continue
    if isinstance(actor,unreal.PersonnelSlidingDoor):
        if (abs(point.x-66520)<100 and abs(point.y)<150) or (
                63600<point.x<66520 and abs(point.y)<1200):
            actor.set_editor_property('hidden',True)
            actor.set_actor_enable_collision(False)
        continue
    if str(actor.get_folder_path()) == 'Orion corridor ceiling kit' or (
            63600<point.x<66520 and abs(point.y)<1200 and any(word in label for word in old_rooms)):
        actor.set_editor_property('hidden',True)
        actor.set_actor_enable_collision(False)
        continue
    if not any(word in label for word in old_levels):
        continue
    if isinstance(actor,unreal.StaticMeshActor):
        c,e = actor.get_actor_bounds(False)
        if abs(c.y)-e.y>=300 or c.z-e.z>z+350:
            continue
        component = actor.static_mesh_component
        if component.static_mesh == cube and c.y-e.y < -300:
            add_piece('Retained outboard structure',c.x-e.x,c.x+e.x,c.y-e.y,-300,
                      c.z-e.z,c.z+e.z,component.get_material(0))
        if component.static_mesh == cube and c.y+e.y > 300:
            add_piece('Retained outboard structure',c.x-e.x,c.x+e.x,300,c.y+e.y,
                      c.z-e.z,c.z+e.z,component.get_material(0))
    elif abs(point.y)>320:
        continue
    actor.set_editor_property('hidden',True)
    actor.set_actor_enable_collision(False)

# Retire the narrower stair replacement pieces as this continuous deck supersedes them.
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == folder and actor.get_actor_label() in (
            'Continuous Deck 11 entrance floor','Continuous Deck 11 entrance ceiling',
            'Straight entrance starboard wall','Straight entrance port wall','Former bypass portal closure'):
        assert actors.destroy_actor(actor)

red = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandRed')
for start_x in range(int(aft),int(front),1200):
    end_x = min(start_x+1200,front)
    add_piece('Six-tile continuous deck',start_x,end_x,-300,300,z-24,z,deck)
    add_piece('Continuous deckhead',start_x,end_x,-300,300,z+350,z+368,matte,False)
    for side in (-1,1):
        a,b=sorted((side*300,side*316))
        add_piece('Deck 11 matte corridor wall',start_x,end_x,a,b,z,z+350,matte)
        a,b=sorted((side*298,side*300))
        add_piece('Deck 11 red stripe',start_x,end_x,a,b,z+98,z+106,red,False)

# Close the former Deck 11 bridge lift lobby while retaining its upper deck service.
add_piece('Former bridge lift deck 11 closure',12100,12510,300,316,z,z+350,matte)
for x in range(int(aft)+250,int(front),500):
    light = actors.spawn_actor_from_class(unreal.PointLight,unreal.Vector(x,0,z+270))
    light.set_actor_label('Deck 11 ceiling light')
    light.set_folder_path(unreal.Name(folder))
    component=light.get_component_by_class(unreal.PointLightComponent)
    component.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
    component.set_intensity(500)
    component.set_attenuation_radius(650)
    component.set_cast_shadows(False)

sign=actors.spawn_actor_from_class(unreal.TextRenderActor,unreal.Vector(69150,-284,z+285),
                                   unreal.Rotator(yaw=90))
sign.set_actor_label('Deck 11 main passage')
sign.set_folder_path(unreal.Name(folder))
text=sign.get_component_by_class(unreal.TextRenderComponent)
text.set_text('DECK 11  /  MAIN PASSAGE')
text.set_world_size(18)
text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
assert levels.save_current_level()
export_layout(start)
unreal.log('ORION_DECK11_STRAIGHT_ENTRANCE_BAKED')
