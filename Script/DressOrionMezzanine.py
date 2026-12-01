"""Replace the loose mezzanine furniture with coherent Orion kit work areas."""
import re
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Ops mezzanine / Work areas'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
ops = '/Game/OrionMarsOperations/Meshes/'
living = '/Game/SciFiOrionMarsLivingQuarters/Meshes/FurnitureMeshes/'
parts = {
    'Control desk': assets.load_asset(ops+'ControlDesk/SM_ControlDeskStriaght'),
    'Console display': assets.load_asset(ops+'ControlDesk/SM_OpsCompScreen'),
    'Workstation seat': assets.load_asset(ops+'Furniture/SM_Chair_D-B_Tall'),
    'Planning table': assets.load_asset(living+'SM_Table_B'),
    'Planning chair': assets.load_asset(living+'SM_Chair_Dinning'),
    'Lounge seat': assets.load_asset(living+'SM_Sofa_LoveSeat_V008'),
    'Lounge coffee table': assets.load_asset(living+'SM_CoffeeTable_C'),
}
assert all(parts.values()),parts
legacy = re.compile(r'^Ready room review / (Port|Starboard) mezzanine (lounge|storage|workstation|planning table)\b')
replaced = 0
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()).startswith(FOLDER):
        assert actors.destroy_actor(actor)
    elif isinstance(actor,unreal.StaticMeshActor) and legacy.match(actor.get_actor_label()):
        assert actors.destroy_actor(actor)
        replaced+=1

FLOOR = -2.341747139
count = 0
def place(folder,label,x,y,z,limits,yaw=0,collision=True):
    global count
    mesh=parts[label]
    bounds=mesh.get_bounds()
    sideways=yaw%180!=0
    width,depth=(bounds.box_extent.y,bounds.box_extent.x) if sideways else (bounds.box_extent.x,bounds.box_extent.y)
    scale=min(limit*50/extent for limit,extent in zip(limits,(width,depth,bounds.box_extent.z)))
    center=unreal.Vector(x*100,y*100,z*100+bounds.box_extent.z*scale)
    offset=unreal.MathLibrary.rotate_angle_axis(bounds.origin*scale,yaw,unreal.Vector(0,0,1))
    actor=actors.spawn_actor_from_class(unreal.StaticMeshActor,center-offset,unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(FOLDER+'/'+folder))
    actor.set_actor_scale3d(unreal.Vector(scale,scale,scale))
    component=actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(mesh)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    origin,extent=actor.get_actor_bounds(False)
    assert 70700<origin.x-extent.x and origin.x+extent.x<71380
    assert 1700<abs(origin.y)-extent.y and abs(origin.y)+extent.y<8500
    count+=1
    return (origin.z+extent.z)/100

for side,name in ((-1,'Port'),(1,'Starboard')):
    for number,position in enumerate((22.,40.,62.,79.),1):
        folder=f'{name}/Workstation {number}'
        y=side*position
        top=place(folder,'Control desk',712.,y,FLOOR,(1.0,2.1,1.02),90)
        place(folder,'Console display',712.15,y,top-.015,(.45,1.20,.60),180,False)
        place(folder,'Workstation seat',710.55,y,FLOOR,(.59,.62,1.08))
    folder=f'{name}/Planning'
    y=side*51.
    place(folder,'Planning table',710.3,y,FLOOR,(1.1,2.8,.88),90)
    for offset in (-.74,.74):
        place(folder,'Planning chair',709.1,y+offset,FLOOR,(.62,.62,1.0))
        place(folder,'Planning chair',711.5,y+offset,FLOOR,(.62,.62,1.0),180)
    folder=f'{name}/Lounge'
    y=side*71.
    place(folder,'Lounge seat',712.5,y,FLOOR,(1.05,2.55,.95),90)
    place(folder,'Lounge coffee table',710.65,y,FLOOR,(.85,1.45,.53),90)

assert count==38,count
assert levels.save_current_level()
unreal.log(f'ORION_MEZZANINE_PROPS_SAVED replaced={replaced} new={count}')
