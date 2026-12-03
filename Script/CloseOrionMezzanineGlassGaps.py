"""Close the mirrored mezzanine glass gaps beside the pilot-lift approach."""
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
folder='Orion mezzanine lift approach glazing'
assert not any(str(a.get_folder_path())==folder for a in actors.get_all_level_actors())
cube=unreal.load_asset('/Engine/BasicShapes/Cube')
glass=unreal.load_asset('/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothTintedGlass')
rail=unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
tile=unreal.load_asset('/Game/Models/Orion/Decks/M_OrionGrayFloor_1m')
assert all((cube,glass,rail,tile))

def block(label,x0,x1,y0,y1,z0,z1,material,collision):
    a=actors.spawn_actor_from_class(unreal.StaticMeshActor,unreal.Vector((x0+x1)/2,(y0+y1)/2,(z0+z1)/2))
    a.set_actor_label(label)
    a.set_folder_path(unreal.Name(folder))
    a.set_actor_scale3d(unreal.Vector((x1-x0)/100,(y1-y0)/100,(z1-z0)/100))
    c=a.static_mesh_component
    c.set_static_mesh(cube)
    c.set_material(0,material)
    c.set_collision_profile_name('BlockAll' if collision else 'NoCollision')

z=-234.1747139
for side,name in ((-1,'Port'),(1,'Starboard')):
    inner,outer=sorted((side*175,side*300))
    block(f'{name} lift bypass floor finish',69743,70150,inner,outer,z-12,z,tile,False)
    a,b=sorted((side*300,side*310))
    block(f'{name} lift bypass side glass',69743,70150,a,b,z+8,z+342,glass,True)
    for dz in (0,342):
        block(f'{name} lift bypass glazing rail',69743,70150,a,b,z+dz,z+dz+8,rail,True)
    a,b=sorted((side*310,side*525))
    block(f'{name} mezzanine gap infill glass',70150,70160,a,b,z+8,z+442,glass,True)
    for dz in (0,442):
        block(f'{name} mezzanine infill glazing rail',70150,70160,a,b,z+dz,z+dz+8,rail,True)

assert levels.save_current_level()
export_layout(start)
unreal.log('ORION_MEZZ_START_GAPS_GLAZED')
unreal.SystemLibrary.quit_editor()
