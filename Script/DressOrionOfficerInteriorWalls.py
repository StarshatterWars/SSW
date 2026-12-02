"""Dress the relocated officer partitions with the corridor kit's matte wall panel."""
from math import ceil
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

FOLDER = 'Orion officer area interior panels'


def dress_walls():
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    mesh = assets.load_asset('/Game/SciFiOrionMarsLivingQuarters/Meshes/BedroomMeshes/SM_BedroomWallPanel')
    matte = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
    assert mesh and matte
    bounds = mesh.get_bounds()
    mesh_axis = 0 if bounds.box_extent.x > bounds.box_extent.y else 90
    count = 0
    for source in actors.get_all_level_actors():
        if str(source.get_folder_path()) == FOLDER:
            assert actors.destroy_actor(source)
            continue
        if not isinstance(source, unreal.StaticMeshActor) or source.get_editor_property('hidden'):
            continue
        label = source.get_actor_label()
        center, extent = source.get_actor_bounds(False)
        if str(source.get_folder_path()) == 'Orion live Deck 11 crossovers' and label in ('Room side wall','Room end wall'):
            room_x = min((-49300,-46700,32350,33450,44450,45550),key=lambda x:abs(x-center.x))
            face = ((1 if center.y<0 else -1) if label == 'Room end wall'
                    else (1 if center.x<room_x else -1))
        else:
            if not (-46600 < center.x < -23800 and abs(center.z+59) < 35):
                continue
            if label.startswith(('Officer quarters side wall ', 'Officer quarters rear wall ')):
                cabin = min((-38000,-34400,-29300,-24700),key=lambda x:abs(x-center.x))
                face = (1 if center.y < 0 else -1) if extent.x > extent.y else (1 if center.x < cabin else -1)
            elif label in ('Officers mess inboard wall','Officers mess end closure'):
                face = -1 if extent.x > extent.y else (1 if center.x < -43400 else -1)
            elif label == 'Officers mess annex side wall':
                face = 1
            else:
                continue

        along_x = extent.x > extent.y
        length = 2*(extent.x if along_x else extent.y)
        axis = 0 if along_x else 90
        sections = ceil(length/300)
        width = length/sections
        yaw = axis+mesh_axis+(180 if face < 0 else 0)
        # Keep the structural partition for collision and put the finish just inside the room.
        for index in range(sections):
            offset = (index+.5)*width-length/2
            if along_x:
                position = unreal.Vector(center.x+offset,center.y+face*(extent.y+4.5),center.z)
            else:
                position = unreal.Vector(center.x+face*(extent.x+4.5),center.y+offset,center.z)
            sx,sy = (width,8) if mesh_axis == 0 else (8,width)
            ext = bounds.box_extent
            transform = unreal.Transform(rotation=unreal.Rotator(yaw=yaw),
                scale=unreal.Vector(sx/(2*ext.x),sy/(2*ext.y),extent.z/ext.z))
            transform.translation = position-transform.transform_location(bounds.origin)
            part = actors.spawn_actor_from_class(unreal.StaticMeshActor,transform.translation,unreal.Rotator(yaw=yaw))
            part.set_actor_scale3d(transform.scale3d)
            part.set_actor_label('Matte interior wall panel')
            part.set_folder_path(unreal.Name(FOLDER))
            component = part.static_mesh_component
            component.set_static_mesh(mesh)
            for slot in range(component.get_num_materials()):
                component.set_material(slot,matte)
            component.set_collision_profile_name('NoCollision')
            count += 1
    assert count > 0
    unreal.log(f'ORION_OFFICER_ROOM_PANEL_FINISH panels={count}')


if __name__ in ('__main__','<run_path>'):
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
    start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
              if isinstance(a,unreal.PlayerStart))
    assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
    dress_walls()
    assert levels.save_current_level()
    export_layout(start)
