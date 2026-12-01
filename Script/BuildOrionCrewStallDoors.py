"""Fit Fenris hinged privacy doors to the authored crew toilet dividers."""
import unreal

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
folder='Orion crew head stall doors'
mesh=unreal.load_asset('/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Bathroom/Fenris_Bathroom_StallDoor01_1')
assert mesh
cube=unreal.load_asset('/Engine/BasicShapes/Cube')
matte=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
bounds=mesh.get_bounds()
extent=bounds.box_extent
source_width_x=extent.x>=extent.y

def spawn(cls,label,point,yaw=0):
    actor=actors.spawn_actor_from_class(cls,point,unreal.Rotator(yaw=yaw))
    assert actor,label
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    return actor

def front_panel(center,length,along_x):
    if length<1:
        return
    actor=spawn(unreal.StaticMeshActor,'Crew stall privacy return',center)
    actor.set_actor_scale3d(unreal.Vector(length/100,.095,1.90) if along_x
                            else unreal.Vector(.095,length/100,1.90))
    component=actor.static_mesh_component
    component.set_static_mesh(cube)
    component.set_material(0,matte)
    component.set_collision_profile_name('BlockAll')

scene=actors.get_all_level_actors()
partitions=[]
fixtures=[]
for actor in scene:
    if str(actor.get_folder_path())==folder:
        assert actors.destroy_actor(actor)
        continue
    if not isinstance(actor,unreal.StaticMeshActor):
        continue
    label=actor.get_actor_label().lower()
    if ('head stall partition' in label or 'toilet privacy partition' in label
            or 'communal toilet stall divider' in label):
        center,size=actor.get_actor_bounds(False)
        partitions.append((label,center,size))
    elif ('head toilet' in label or 'communal toilet' in label) and 'divider' not in label:
        fixtures.append(actor.get_actor_bounds(False))

count=0
for toilet,size in fixtures:
    floor=toilet.z-size.z
    possible=[]
    for label,c,e in partitions:
        if abs(c.z-e.z-floor)>18:
            continue
        if 'toilet privacy partition' in label:
            if abs(c.x-toilet.x)<95 and 50<abs(c.y-toilet.y)<115:
                possible.append(((c-toilet).length(),False,1.,c.x+e.x,toilet.y,102.5))
        elif abs(c.x-toilet.x)<105 and 10<abs(c.y-toilet.y)<105:
            sign=1. if c.y>toilet.y else -1.
            whole=110. if 'head stall partition' in label else 65.
            possible.append(((c-toilet).length(),True,sign,c.y+sign*e.y,toilet.x,whole))
    if not possible:
        continue
    _,along_x,outward,entry,axis,half_span=min(possible)
    half_door=53.
    z=floor+95.
    center=unreal.Vector(axis,entry,z) if along_x else unreal.Vector(entry,axis,z)
    pivot=center-unreal.Vector(half_door if along_x else 0,0 if along_x else half_door,0)
    actor=spawn(unreal.OrionCabinetDoorActor,f'Crew head / Fenris privacy door {count+1:03d}',pivot)
    actor.set_editor_property('swing_degrees',-90.*outward if along_x else 90.*outward)
    actor.set_editor_property('closed_collision_extent',
        unreal.Vector(half_door,5,95) if along_x else unreal.Vector(5,half_door,95))
    leaf=actor.get_editor_property('leaf')
    leaf.set_static_mesh(mesh)
    scale=unreal.Vector((half_door if source_width_x else 4.5)/max(extent.x,.1),
                        (4.5 if source_width_x else half_door)/max(extent.y,.1),
                        95/max(extent.z,.1))
    yaw=0 if source_width_x==along_x else 90
    o=bounds.origin
    offset=unreal.MathLibrary.rotate_angle_axis(
        unreal.Vector(o.x*scale.x,o.y*scale.y,o.z*scale.z),yaw,unreal.Vector(0,0,1))
    leaf.set_relative_transform(unreal.Transform(
        location=center-pivot-offset,rotation=unreal.Rotator(yaw=yaw),scale=scale),False,True)
    for sign in (-1,1):
        strip=sign*(half_span+half_door)/2
        front_panel(center+unreal.Vector(strip if along_x else 0,0 if along_x else strip,0),
                    half_span-half_door,along_x)
    count+=1
assert count==len(fixtures)==len(partitions),(count,len(fixtures),len(partitions))
assert levels.save_current_level()
unreal.log(f'ORION_FENRIS_CREW_STALLS doors={count} fixtures={len(fixtures)} partitions={len(partitions)}')
