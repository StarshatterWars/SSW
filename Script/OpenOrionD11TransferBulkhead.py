"""Open the Deck 11 personnel passage through the fighter transfer wall."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Script'))
from ExportOrionLaunchLayout import export_layout

levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start,=(a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
wall,=(a for a in actors.get_all_level_actors() if a.get_actor_label()=='Transverse junction far wall')
c,e=wall.get_actor_bounds(False)
assert abs(c.x+42720)<1 and abs(c.y)<1
floor=-234.1747139
mesh=wall.static_mesh_component.static_mesh
material=wall.static_mesh_component.get_material(0)
folder=wall.get_folder_path()

def panel(name,y0,y1,z0,z1):
    a=actors.spawn_actor_from_class(unreal.StaticMeshActor,unreal.Vector(c.x,(y0+y1)/2,(z0+z1)/2))
    a.set_actor_label('Transverse junction far wall '+name)
    a.set_folder_path(folder)
    a.set_actor_scale3d(unreal.Vector(2*e.x/100,(y1-y0)/100,(z1-z0)/100))
    m=a.static_mesh_component
    m.set_static_mesh(mesh)
    m.set_material(0,material)
    m.set_collision_profile_name('BlockAll')

panel('below Deck 11',c.y-e.y,c.y+e.y,c.z-e.z,floor)
panel('port return',c.y-e.y,-300,floor,c.z+e.z)
panel('starboard return',300,c.y+e.y,floor,c.z+e.z)
panel('header',-300,300,floor+350,c.z+e.z)
assert actors.destroy_actor(wall)
assert levels.save_current_level()
export_layout(start)
unreal.log('ORION_D11_TRANSFER_BULKHEAD_PORTAL_BAKED')
unreal.SystemLibrary.quit_editor()
