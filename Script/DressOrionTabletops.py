"""Set out drinks and secure the playing pieces on Orion's rec tables."""
from collections import defaultdict
from math import atan2, degrees
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion tabletop dressing'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)

kit='/Game/SciFiOrionMarsLivingQuarters/Meshes/KitchenMeshes/'
glass = assets.load_asset(kit+'SM_GlassCup')
liquid = assets.load_asset(kit+'SM_GlassCupLiquid')
chair_mesh = assets.load_asset('/Game/PoolArcadeAndBar/Meshes/SM_Chair')
assert glass and liquid and chair_mesh
old_game_meshes={'SM_Pool_Table','SM_Pool_Cue_Stand','SM_Arcade_Machine','SM_Pinball_Machine',
                 'SM_Foosball','SM_Poker_Table','SM_Chair'}
for actor in actors.get_all_level_actors():
    if (not isinstance(actor,unreal.StaticMeshActor)
            or not str(actor.get_folder_path()).startswith('Orion recreation lounge furnishings/')):
        continue
    mesh=actor.get_component_by_class(unreal.StaticMeshComponent).get_editor_property('static_mesh')
    if mesh and mesh.get_name() in old_game_meshes:
        assert actors.destroy_actor(actor)
scene = actors.get_all_level_actors()
cards = {}
lounge = []
old_chairs = []

def rec_side_floor(location):
    return (18100<abs(location.y)<19400 and
            any(abs(location.z-100*z)<140 for z in (18.30,28.25)))

# The earlier refreshment station sat across the approach to the hockey tables.
refreshments = {
    'Rec gallery refreshment counter':(24.,190.,30.25,181.),
    'Rec gallery hot drinks dispenser':(24.58,190.,30.83,181.),
    'Rec gallery coffee table':(24.,187.65,30.65,187.2),
    'Operations Center coffee mug':(24.,187.65,30.65,187.2),
}
for actor in scene:
    layout=refreshments.get(actor.get_actor_label())
    if layout:
        old_x,old_y,new_x,new_y=layout
        center,_=actor.get_actor_bounds(False)
        for x0,floor in ((464.,28.25),(528.,18.30)):
            if (abs(center.x-100*(x0+old_x))<8 and abs(abs(center.y)-100*old_y)<8
                    and abs(center.z-100*floor)<180):
                side=1 if center.y>0 else -1
                actor.add_actor_world_offset(unreal.Vector(100*(new_x-old_x),side*100*(new_y-old_y),0),
                                             False,True)
                break

for actor in scene:
    folder = str(actor.get_folder_path())
    label = actor.get_actor_label()
    if folder == FOLDER:
        assert actors.destroy_actor(actor)
    elif label=='Card table' and folder.startswith('Orion recreation games/'):
        cards[folder]=actor
    elif ((label.startswith('Forward windows / ') and label.endswith(' table')
           and rec_side_floor(actor.get_actor_location()))
          or label in ('Lounge coffee table','Rec gallery coffee table')):
        lounge.append(actor)
    elif label.startswith('Forward windows / ') and label.endswith(' chair') and rec_side_floor(actor.get_actor_location()):
        old_chairs.append(actor)

assert len(cards)==8 and lounge
keep=unreal.AttachmentRule.KEEP_WORLD
layers=defaultdict(int)
attached=0
for actor in scene:
    folder = str(actor.get_folder_path())
    label = actor.get_actor_label()
    if folder not in cards or label not in ('Playing card','Poker chip stack'):
        continue
    table=cards[folder]
    center,extent=table.get_actor_bounds(False)
    detail,detail_extent=actor.get_actor_bounds(False)
    # Offset overlapping paper cards by their thickness to prevent coplanar flicker.
    layer=layers[folder]
    if label=='Playing card':
        actor.add_actor_world_offset(unreal.Vector(0,0,center.z+extent.z+.18+layer*.055
                                                 -detail.z+detail_extent.z),False,True)
        layers[folder]+=1
    actor.attach_to_actor(table,'',keep,keep,keep,False)
    assert actor.get_attach_parent_actor()==table
    attached+=1
assert attached==64

def prop(label,model,base,size,yaw=0,collision=False,parent=None):
    bounds=model.get_bounds()
    scale=unreal.Vector(*(wanted*.5/extent for wanted,extent in
                          zip(size,(bounds.box_extent.x,bounds.box_extent.y,bounds.box_extent.z))))
    offset=unreal.Vector(bounds.origin.x*scale.x,bounds.origin.y*scale.y,bounds.origin.z*scale.z)
    offset=unreal.MathLibrary.rotate_angle_axis(offset,yaw,unreal.Vector(0,0,1))
    actor=actors.spawn_actor_from_class(unreal.StaticMeshActor,base+unreal.Vector(0,0,size[2]/2)-offset,
                                       unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER))
    actor.set_actor_scale3d(scale)
    component=actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(model)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    if parent:
        actor.attach_to_actor(parent,'',keep,keep,keep,False)
        assert actor.get_attach_parent_actor()==parent
    return actor

for table in (*cards.values(),*lounge):
    c,e=table.get_actor_bounds(False)
    for flip in (-1,1):
        x=c.x+flip*min(57.,e.x*.61)
        y=c.y+flip*min(33.,e.y*.47)
        z=c.z+e.z+.12
        prop('Drinking glass',glass,unreal.Vector(x,y,z),(7.8,7.8,11.),parent=table)
        prop('Drink in glass',liquid,unreal.Vector(x,y,z+1.6),(6.5,6.5,3.9),parent=table)

for old in old_chairs:
    c,e=old.get_actor_bounds(False)
    targets=[table for table in lounge
             if abs(table.get_actor_location().z-c.z)<90 and (table.get_actor_location()-c).length()<320]
    if not targets:
        continue
    table=min(targets,key=lambda t:(t.get_actor_location()-c).length())
    center,_=table.get_actor_bounds(False)
    yaw=degrees(atan2(center.y-c.y,center.x-c.x))
    old.set_actor_hidden_in_game(True)
    old.set_actor_enable_collision(False)
    prop('Inward-facing lounge chair',chair_mesh,unreal.Vector(c.x,c.y,c.z-e.z),
         (54.,54.,100.),yaw,True)

assert levels.save_current_level()
unreal.log(f'ORION_TABLETOP_DRESSING_SAVED glasses={2*(len(cards)+len(lounge))} tabletop={attached}')
