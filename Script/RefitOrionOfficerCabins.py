"""Fit the existing editable officer cabins with usable heads and darker slate."""
from collections import defaultdict
import re
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion officer cabin refit'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
edit = unreal.MaterialEditingLibrary
assert levels.load_level(MAP)
scene = actors.get_all_level_actors()
for actor in scene:
    if str(actor.get_folder_path()).startswith(FOLDER):
        assert actors.destroy_actor(actor)

slate_folder = '/Game/ThirdPerson/OrionLaunchBayMakeover'
slate = assets.load_asset(slate_folder+'/M_OrionMezzanineSlate')
dark_path = slate_folder+'/M_OrionOfficerCabinSlate'
dark = assets.load_asset(dark_path) if assets.does_asset_exist(dark_path) else None
if not dark:
    dark = assets.duplicate_asset(slate.get_path_name(),dark_path)
    assert dark
    color = edit.get_material_property_input_node(dark,unreal.MaterialProperty.MP_BASE_COLOR)
    shade = edit.create_material_expression(dark,unreal.MaterialExpressionMultiply,320,0)
    shade.set_editor_property('const_b',.52)
    assert edit.connect_material_expressions(color,'',shade,'A')
    assert edit.connect_material_property(shade,'',unreal.MaterialProperty.MP_BASE_COLOR)
    edit.recompile_material(dark)
    assert assets.save_loaded_asset(dark)

cube = assets.load_asset('/Engine/BasicShapes/Cube')
matte = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
leaf = assets.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_')
assert all((cube,matte,leaf))
deck_heights = {10:185.8252861,11:-234.1747139,12:-654.1747139}
rooms = defaultdict(list)
for actor in scene:
    if not isinstance(actor,unreal.StaticMeshActor):
        continue
    match = re.match(r'Deck (10|11|12) / Cabin (\d+) / ',actor.get_actor_label())
    if match:
        rooms[int(match[1]),int(match[2])].append(actor)
assert len(rooms)==72,len(rooms)

def spawn(cls,name,x,y,z,yaw=0):
    actor=actors.spawn_actor_from_class(cls,unreal.Vector(x,y,z),unreal.Rotator(yaw=yaw))
    assert actor,name
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor

def panel(name,x0,x1,y0,y1,z0,z1,material):
    actor=spawn(unreal.StaticMeshActor,name,(x0+x1)/2,(y0+y1)/2,(z0+z1)/2)
    actor.set_actor_scale3d(unreal.Vector((x1-x0)/100,(y1-y0)/100,(z1-z0)/100))
    actor.static_mesh_component.set_static_mesh(cube)
    actor.static_mesh_component.set_material(0,material)
    actor.static_mesh_component.set_collision_profile_name('BlockAll' if material!=dark else 'NoCollision')

def mesh_name(actor):
    return actor.static_mesh_component.get_editor_property('static_mesh').get_name().lower()

def bounds(group):
    rows=[a.get_actor_bounds(False) for a in group]
    return tuple((min(getattr(c,axis)-getattr(e,axis) for c,e in rows),
                  max(getattr(c,axis)+getattr(e,axis) for c,e in rows)) for axis in ('x','y','z'))

def move(group,dx,dy,dz=0):
    offset=unreal.Vector(dx,dy,dz)
    for actor in group:
        actor.set_actor_location(actor.get_actor_location()+offset,False,True)

def place_against(group,x_edge,y_edge,side,z=None):
    if not group:
        return
    x,y,floor=bounds(group)
    move(group,x_edge-x[0],y_edge-(y[0] if side<0 else y[1]),0 if z is None else z-floor[0])

for (deck,number),group in sorted(rooms.items()):
    index=number-deck*100-1
    row=index%2
    x0=48700+(index//2)*675
    x1=x0+675
    z=deck_heights[deck]
    y0,y1=(-2900,-2220) if row==0 else (-1780,-1100)
    side=-1 if row==0 else 1
    outer=y0 if row==0 else y1
    head_front=outer-side*265
    inner=outer-side*12
    bed=[a for a in group if mesh_name(a) in ('sm_bedframev001','sm_bedroomshelf','sm_mattress','sm_bedroompillow')]
    head=[a for a in group if re.search(r'shower|towel|toliet|toilet',mesh_name(a))]
    assert bed and head,number
    place_against(bed,x0+19,inner,side)
    place_against(head,x1-244,inner,side)
    for toilet in (a for a in head if re.search(r'toliet|toilet',mesh_name(a))):
        _,_,vertical=bounds([toilet])
        move([toilet],0,0,z+2-vertical[0])
    closets=[a for a in group if re.search(r'closet|hanger|clothing',mesh_name(a))]
    desk=[a for a in group if 'bedroomdesk' in mesh_name(a)]
    near=y1-12 if row==0 else y0+12
    place_against(closets,x0+19,near,-side)
    place_against(desk,x0+19,near+side*127,-side)

    panel(f'Officer cabin {number} darker slate',x0,x1,y0,y1,z+.4,z+1.4,dark)
    partition_x=x1-270
    min_y,max_y=sorted((outer,head_front))
    panel(f'Officer cabin {number} head side partition',partition_x-6,partition_x+6,min_y,max_y,z,z+292,matte)
    center=x1-151
    low,high=center-63,center+63
    for a,b in ((partition_x,low),(high,x1)):
        panel(f'Officer cabin {number} head jamb',a,b,head_front-6,head_front+6,z,z+292,matte)
    panel(f'Officer cabin {number} head lintel',low,high,head_front-6,head_front+6,z+210,z+292,matte)
    door=spawn(unreal.PersonnelSlidingDoor,f'Officer cabin {number} head automatic door',
               center,head_front,z+105,180)
    door.set_actor_scale3d(unreal.Vector(126/174.,.64,1))
    component=door.get_editor_property('leaf_mesh')
    component.set_static_mesh(leaf)
    b=leaf.get_bounds()
    scale=unreal.Vector(87/max(b.box_extent.x,1),10/max(b.box_extent.y,1),105/max(b.box_extent.z,1))
    component.set_relative_scale3d(scale)
    component.set_relative_location(unreal.Vector(-b.origin.x*scale.x,-b.origin.y*scale.y,-b.origin.z*scale.z),False,True)

assert levels.save_current_level()
unreal.log(f'ORION_OFFICER_CABINS_REFITTED rooms={len(rooms)}')
