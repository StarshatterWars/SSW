"""Fit a short sample of the repeatable Orion corridor kit on the 1 m grid."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from OrionCorridorInstances import instance

MAP = '/Game/ThirdPerson/Maps/OrionCorridorModuleReview'
PACK = '/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Corridor/'
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
assert levels.load_level(MAP) if assets.does_asset_exist(MAP) else levels.new_level(MAP)
folder = 'Orion corridor mesh sample'
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == folder:
        assert actors.destroy_actor(actor)

floor = assets.load_asset(PACK+'Fenris_Corridor_C_Floor_B_450x300cm_002')
ceiling = assets.load_asset(PACK+'Fenris_Corridor_C_Ceiling_B_450x300cm_003')
wall = assets.load_asset('/Game/SciFiOrionMarsLivingQuarters/Meshes/BedroomMeshes/SM_BedroomWallPanel')
cube = assets.load_asset('/Engine/BasicShapes/Cube')
matte = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
slate = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
charcoal = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
red = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandRed')
pipe = assets.load_asset('/Game/ScifiInteriorBundle/SciFiInterior2/Meshes/SM_Pipeline_B_4m')
return_pipe = assets.load_asset('/Game/ScifiInteriorBundle/SciFiInterior2/Meshes/SM_Pipeline_A_4m')
assert pipe and return_pipe
return_axis = 0 if return_pipe.get_bounds().box_extent.x > return_pipe.get_bounds().box_extent.y else 90
pipe_axis = 0 if pipe.get_bounds().box_extent.x > pipe.get_bounds().box_extent.y else 90
assert all((floor, ceiling, wall, cube, matte, slate, charcoal, red))

def spawn(cls, name, point, yaw=0):
    a = actors.spawn_actor_from_class(cls, unreal.Vector(*point), unreal.Rotator(yaw=yaw))
    assert a, name
    a.set_actor_label(name)
    a.set_folder_path(unreal.Name(folder))
    return a

def fit(name, mesh, point, dims, material, yaw=0, collision=False):
    bounds = mesh.get_bounds()
    ext = bounds.box_extent
    # A quarter turn exchanges the mesh's local horizontal dimensions.
    sx,sy,sz = (dims[1],dims[0],dims[2]) if yaw % 180 == 90 else dims
    scale = unreal.Vector(sx/(2*ext.x),sy/(2*ext.y),sz/(2*ext.z))
    rotation = unreal.Rotator(yaw=yaw)
    shape = unreal.Transform(rotation=rotation, scale=scale)
    origin = unreal.Vector(*point)-shape.transform_location(bounds.origin)
    actor = spawn(unreal.StaticMeshActor,name,(origin.x,origin.y,origin.z),yaw)
    actor.set_actor_scale3d(scale)
    comp=actor.static_mesh_component
    comp.set_static_mesh(mesh)
    for i in range(comp.get_num_materials()):
        comp.set_material(i,material)
    comp.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    p,e=actor.get_actor_bounds(False)
    assert max(abs(a-b) for a,b in zip((p.x,p.y,p.z),point))<.2
    assert max(abs(a-b) for a,b in zip((2*e.x,2*e.y,2*e.z),dims))<.2
    return actor

wall_axis = 0 if wall.get_bounds().box_extent.x > wall.get_bounds().box_extent.y else 90
for bay in range(4):
    x=150+300*bay
    for y in (-150,150):
        fit('Standard floor mesh',floor,(x,y,-.5),(300,300,1),slate,yaw=90)
    parts = {}
    for y, side in ((-150,'Port'),(150,'Starboard')):
        parts[side+'Ceiling'] = fit('Standard ceiling mesh',ceiling,
            (x,y,357),(300,300,14),charcoal)
        pipe_y = -205 if y < 0 else 205
        parts[side+'Pipe'] = fit('Overhead pipe run',pipe,
            (x,pipe_y,338),(300,26,25),charcoal,yaw=pipe_axis)
        direction = -1 if y < 0 else 1
        parts[side+'ReturnPipe'] = fit('Overhead return pipe',return_pipe,
            (x,pipe_y+direction*31,344),(300,16,15),charcoal,yaw=return_axis)
        parts[side+'ServicePipe'] = fit('Overhead service pipe',pipe,
            (x,pipe_y-direction*27,345),(300,12,12),charcoal,yaw=pipe_axis)
    ceiling_variant = 'BP_OrionCorridorCeiling'
    if bay == 2:
        ceiling_variant += '_Junction'
        for offset, name in ((-95,'Aft'),(95,'Fore')):
            parts[name+'CrossPipe'] = fit('Transverse ceiling pipe',return_pipe,
                (x+offset,0,311),(17,600,17),charcoal,yaw=return_axis+90)
    instance(ceiling_variant,'Ceiling and piping section '+str(bay+1),
             unreal.Vector(x,0,350),parts)
    for side in (-1,1):
        panel = fit('Standard wall mesh',wall,(x,side*311,175),(300,22,350),matte,
            wall_axis+(180 if side<0 else 0),True)
        backing = fit('Solid matte wall backing',cube,(x,side*323,175),(300,2,350),matte)
        stripe = fit('Deck 11 red wall band',cube,(x,side*299.25,102),(300,.5,8),red)
        hand = 'Port' if side < 0 else 'Starboard'
        parts = {'WallPanel':panel,'Backing':backing,'Stripe':stripe}
        variant = f'BP_OrionCorridorWall_{hand}'
        if bay == 2:
            variant += '_DeckIndicator'
        parts['SignHousing'] = fit('Deck indicator housing',cube,
            (x,side*296,174),(76,4,42),charcoal)
        sign = spawn(unreal.TextRenderActor,'Deck indicator text',
            (x,side*293.7,174),-side*90)
        text = sign.get_component_by_class(unreal.TextRenderComponent)
        text.set_text('DECK 11')
        text.set_world_size(13)
        text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
        parts['SignText'] = sign
        instance(variant,f'{hand} wall section {bay+1}',
                 unreal.Vector(x,side*300,0),parts,show_indicator=(bay == 2))
    lamp = spawn(unreal.PointLight,'Bay light',(x,0,260)).get_component_by_class(unreal.PointLightComponent)
    lamp.set_intensity(460)
    lamp.set_attenuation_radius(500)
    lamp.set_cast_shadows(False)
fit('Continuous floor collision',cube,(600,0,-7),(1200,600,14),slate,collision=True).static_mesh_component.set_visibility(False)
for x in (-9,1209):
    fit('Sample end bulkhead',cube,(x,0,175),(18,644,350),matte,collision=True)
# A wider wall reserves both sliding pockets, and the center accepts either door mode.
door_anchor = unreal.Vector(750,0,0)
door_parts = {}
for name, start, end, bottom, top in (
        ('PortPocket',-385,-178,0,350),('StarboardPocket',178,385,0,350),
        ('DoorHeader',-178,178,218,350),('DoorInfill',-89,89,0,218),
        ('DoubleDoorLeft',-178,-89,0,218),('DoubleDoorRight',89,178,0,218)):
    door_parts[name] = fit(name,cube,
        (door_anchor.x+(start+end)/2,0,(bottom+top)/2),(end-start,24,top-bottom),matte,collision=True)
for name, x in (('Stripe',-281.5),('StripeRight',281.5)):
    door_parts[name] = fit(name,cube,(door_anchor.x+x,-12.5,102),(207,.5,8),red)
double_bp_name = 'BP_OrionCorridorWall_DoubleDoor'
double_bp_path = '/Game/ThirdPerson/OrionWayfinding/Circulation/'+double_bp_name
first_double_template = not assets.does_asset_exist(double_bp_path)
double_panel = instance(double_bp_name,'Double sliding bulkhead sample',door_anchor,door_parts,show_indicator=False)
mount = unreal.Transform(location=unreal.Vector(0,0,105),scale=unreal.Vector(1,1,1))
if first_double_template:
    bp = assets.load_asset(double_bp_path)
    defaults = unreal.get_default_object(bp.generated_class())
    defaults.set_editor_property('has_double_door',True)
    defaults.set_editor_property('door_mount',mount)
    assert assets.save_loaded_asset(bp,False)
double_panel.set_editor_property('has_double_door',True)
double_panel.set_editor_property('door_mount',mount)
double_panel.set_editor_property('door_label','DOUBLE BULKHEAD')
double_panel.set_actor_rotation(unreal.Rotator(yaw=90),False)

spawn(unreal.PlayerStart,'Manny / Module sample',(140,0,100))
assert levels.save_current_level()
unreal.log('ORION_CORRIDOR_MODULE_REVIEW_SAVED 4 bays, 600 cm clear width, continuous red stripe')
