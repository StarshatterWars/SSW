"""Add native sleep anchors to the officer beds and apartment review bed."""
from math import atan2, degrees, hypot
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Script'))
from ExportOrionLaunchLayout import export_layout

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
folder='Orion interactive beds'

def fit_beds(apartment):
    name='OrionOfficerApartment' if apartment else 'OrionCentralCoreReview'
    assert levels.load_level('/Game/ThirdPerson/Maps/'+name)
    scene=actors.get_all_level_actors()
    mattresses=[]
    pillows={}
    for actor in scene:
        if str(actor.get_folder_path())==folder:
            assert actors.destroy_actor(actor)
        elif isinstance(actor,unreal.StaticMeshActor):
            mesh=actor.static_mesh_component.get_editor_property('static_mesh')
            if not mesh:
                continue
            key=str(actor.get_folder_path())
            if mesh.get_name()=='SM_Mattress':
                mattresses.append((key,actor))
            elif 'bedroompillow' in mesh.get_name().lower() or actor.get_actor_label()=='Berth pillow':
                pillows[key]=actor.get_actor_bounds(False)[0]
    count=0
    for key,mattress in mattresses:
        center,extent=mattress.get_actor_bounds(False)
        head=pillows.get(key)
        if head is None:
            continue
        if extent.x>extent.y:
            yaw=0. if head.x>center.x else 180.
        else:
            yaw=90. if head.y>center.y else -90.
        offset=unreal.MathLibrary.rotate_angle_axis(unreal.Vector(7,13,0),yaw,unreal.Vector(0,0,1))
        anchor=actors.spawn_actor_from_class(unreal.OrionBedActor,
            center+offset+unreal.Vector(0,0,extent.z+5),unreal.Rotator(yaw=yaw))
        assert anchor
        anchor.set_actor_label('Sleep anchor / '+mattress.get_actor_label())
        anchor.set_folder_path(unreal.Name(folder))
        count+=1
    chairs = []
    desks = {}
    for actor in scene:
        if not isinstance(actor,unreal.StaticMeshActor):
            continue
        label = actor.get_actor_label()
        if (apartment and label=='Desk chair') or (not apartment and label.endswith(' chair')
                                                    and 'bridge stations ' in label.lower()):
            chairs.append(actor)
        elif label == 'Workstation':
            desks['Desk chair'] = actor.get_actor_bounds(False)[0]
        elif label.endswith(' desk') and 'bridge stations ' in label.lower():
            desks[label.removesuffix(' desk')+' chair'] = actor.get_actor_bounds(False)[0]
    for chair in chairs:
        label=chair.get_actor_label()
        center, extent=chair.get_actor_bounds(False)
        goal=desks[label]
        dx,dy=goal.x-center.x,goal.y-center.y
        distance=hypot(dx,dy)
        assert distance>0,label
        forward=unreal.Vector(dx/distance,dy/distance,0)
        yaw=degrees(atan2(forward.y,forward.x))-90.
        point=center+forward*30.33
        point.z=center.z-extent.z+2.
        seat=actors.spawn_actor_from_class(unreal.OrionSeatActor,point,unreal.Rotator(yaw=yaw))
        seat.set_actor_label('Seat anchor / '+label)
        seat.set_folder_path(unreal.Name(folder))
    assert len(chairs)==(1 if apartment else 20),(name,len(chairs))
    unreal.log(f'ORION_SEATS_AUTHORED map={name} count={len(chairs)}')
    assert (count==1 if apartment else count>=78),(name,count,len(mattresses))
    assert levels.save_current_level()
    unreal.log(f'ORION_SLEEP_BEDS_AUTHORED map={name} count={count}')

fit_beds(True)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
fit_beds(False)
export_layout(start,include_review_signs=True)
unreal.log('ORION_SLEEP_LAYOUT_BAKED')
