"""Dress the lower center-island machinery room with editable Orion kit props."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Launch center island/Machinery kit props'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
supports = [actor for actor in actors.get_all_level_actors()
            if 'machinery shop floor collision' in actor.get_actor_label()]
assert supports, 'Lower machinery room floor is missing'
support = max(supports,key=lambda actor: actor.get_actor_bounds(False)[1].x)
center,extent = support.get_actor_bounds(False)
assert 80000 < center.x < 86000 and extent.y > 600,(center,extent)
floor = (center.z+extent.z)/100

living = '/Game/SciFiOrionMarsLivingQuarters/Meshes/IndustrPropsMeshes/'
ops = '/Game/OrionMarsOperations/Meshes/'
parts = {
    'Service tank': assets.load_asset(living+'SM_WaterTank'),
    'Maintenance drum': assets.load_asset(living+'SM_PlasticDrum'),
    'Spares crate': assets.load_asset(ops+'Furniture/SM_Crate_1'),
    'Service panel': assets.load_asset(ops+'Airlock/SM_AirlockControlPanel'),
    'Overhead hose assembly': assets.load_asset(ops+'Floors_Ceilings/SM_CeilingHoses_A'),
}
assert all(parts.values()),parts

for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path())==FOLDER:
        assert actors.destroy_actor(actor)

count=0
def place(label,x,y,z,limits,yaw,on_floor=True,collision=True):
    global count
    mesh=parts[label]
    bounds=mesh.get_bounds()
    size=bounds.box_extent*2
    scale=min(limit*100/axis for limit,axis in zip(limits,(size.x,size.y,size.z)))
    center=unreal.Vector(100*x,100*y,100*z+(bounds.box_extent.z*scale if on_floor else 0))
    offset=unreal.MathLibrary.rotate_angle_axis(bounds.origin*scale,yaw,unreal.Vector(0,0,1))
    actor=actors.spawn_actor_from_class(unreal.StaticMeshActor,center-offset,unreal.Rotator(yaw=yaw))
    actor.set_actor_label('Machinery room / '+label)
    actor.set_folder_path(unreal.Name(FOLDER))
    actor.set_actor_scale3d(unreal.Vector(scale,scale,scale))
    component=actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(mesh)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    origin,extent=actor.get_actor_bounds(False)
    assert origin.x-extent.x>73500 and origin.x+extent.x<91200
    assert abs(origin.y)-extent.y>350 and abs(origin.y)+extent.y<630
    assert floor*100-3<=origin.z-extent.z and origin.z+extent.z<(floor+4.23)*100
    count+=1

for index,side in enumerate((-1,1)):
    yaw=180*index
    for x in (749.,803.,863.):
        place('Service tank',x,side*5.06,floor,(2.2,1.64,2.5),yaw)
        place('Maintenance drum',x+2.1,side*5.20,floor,(1.,.88,1.05),yaw)
    for x in (774.,834.,893.):
        place('Spares crate',x,side*4.97,floor,(2.2,1.45,1.4),yaw)
        place('Service panel',x,side*5.85,floor+1.62,(1.45,.55,1.2),yaw,False)
        place('Overhead hose assembly',x,side*5.2,floor+3.82,(3.5,1.60,.58),yaw,False,False)

assert count==30,count
assert levels.save_current_level()
unreal.log(f'ORION_MACHINERY_PROPS_SAVED count={count} floor={floor:.3f}')
