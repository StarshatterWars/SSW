"""Install the welded Deck 10 passage over the existing fighter transfer deck."""
from pathlib import Path
import sys
import unreal

ROOT = Path(unreal.Paths.project_dir())
sys.path.insert(0, str(ROOT / 'Script'))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
source, = [a for a in scene if a.get_actor_label() == 'Deck 10 welded slab']
assert source.get_actor_location().length() < .1
donor = source.static_mesh_component.static_mesh
assert donor.get_name() in ('Orion_D10_Floor_HullSpanReview', 'Orion_D10_Floor_EngineeringSpine')
materials = {str(slot.get_editor_property('imported_material_slot_name')): donor.get_material(i)
             for i, slot in enumerate(donor.get_editor_property('static_materials'))}
folder = unreal.Name('Orion Deck 10 engineering spine')
name = 'Orion_D10_Floor_EngineeringSpine'
destination = '/Game/Models/Orion/Decks'
options = unreal.FbxImportUI()
options.set_editor_property('automated_import_should_detect_type', False)
options.set_editor_property('mesh_type_to_import', unreal.FBXImportType.FBXIT_STATIC_MESH)
options.set_editor_property('import_materials', False)
options.set_editor_property('import_textures', False)
options.static_mesh_import_data.set_editor_property('auto_generate_collision', False)
task = unreal.AssetImportTask()
for key, value in dict(filename=str(ROOT/'ArtSource/Assets/Orion/Decks'/f'{name}.fbx'),
                       destination_path=destination, options=options,
                       automated=True, save=False, replace_existing=True).items():
    task.set_editor_property(key, value)
if not assets.does_asset_exist(f'{destination}/{name}'):
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
mesh = assets.load_asset(f'{destination}/{name}')
assert mesh
for i, slot in enumerate(mesh.get_editor_property('static_materials')):
    mesh.set_material(i, materials[str(slot.get_editor_property('imported_material_slot_name'))])
mesh.get_editor_property('body_setup').set_editor_property(
    'collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
bounds = mesh.get_bounds()
assert abs(bounds.origin.z + bounds.box_extent.z - 185.8252861) < .2, bounds
assert assets.save_loaded_asset(mesh, False)
source.static_mesh_component.set_static_mesh(mesh)
source.static_mesh_component.set_collision_profile_name('BlockAll')

for actor in scene:
    if actor.get_folder_path() == folder:
        assert actors.destroy_actor(actor)
    elif isinstance(actor, unreal.StaticMeshActor) and str(actor.get_folder_path()) == 'Orion Deck 10 replacement':
        if actor.get_actor_label() != 'Matte wall':
            continue
        center, extent = actor.get_actor_bounds(False)
        if (any(abs(center.x - end) < 1 for end in (-43300, -12100))
                and abs(center.y) < 1 and abs(extent.y - 300) < 1):
            assert actors.destroy_actor(actor)
scene = actors.get_all_level_actors()
cube = assets.load_asset('/Engine/BasicShapes/Cube')
wall = materials['Orion_Slab_Edge']
ceiling = materials['Orion_Ceiling_1m']
floor_z = 185.8252861

def block(label, x0, x1, y0, y1, z0, z1, material):
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,
        unreal.Vector((x0+x1)/2, (y0+y1)/2, (z0+z1)/2))
    actor.set_actor_label(label)
    actor.set_folder_path(folder)
    actor.set_actor_scale3d(unreal.Vector((x1-x0)/100, (y1-y0)/100, (z1-z0)/100))
    actor.static_mesh_component.set_static_mesh(cube)
    actor.static_mesh_component.set_material(0, material)
    actor.static_mesh_component.set_collision_profile_name('BlockAll')

roofs = {'Transverse junction roof': (-42700,-37900,13400),
         'Approach roof': (-37900,-12700,3440)}
removed = 0
for actor in scene:
    if str(actor.get_folder_path()) != 'Lower fighter transfer deck':
        continue
    if actor.get_actor_label() in (*roofs, 'Transverse junction far wall header'):
        assert actors.destroy_actor(actor)
        removed += 1
assert removed in (0, 3), removed
for label, (x0,x1,half) in roofs.items():
    for y0,y1 in ((-half,-300),(300,half)):
        block(label+' beside Deck 10 spine', x0,x1,y0,y1,330,380,wall)
block('Transfer header below Deck 10 deck', -42740,-42700,-300,300,115.825,152.825,wall)
for y0,y1 in ((-316,-300),(300,316)):
    block('Deck 10 engineering spine wall',-43300,-12100,y0,y1,floor_z,floor_z+330,wall)
block('Deck 10 engineering spine ceiling',-43300,-12100,-316,316,floor_z+330,floor_z+350,ceiling)
for x in range(-41800,-12700,1800):
    light=actors.spawn_actor_from_class(unreal.PointLight,unreal.Vector(x,0,floor_z+306))
    light.set_actor_label('Deck 10 engineering spine light')
    light.set_folder_path(folder)
    component=light.get_component_by_class(unreal.PointLightComponent)
    component.set_intensity(1600)
    component.set_attenuation_radius(1650)
    component.set_cast_shadows(False)

start, = [a.get_actor_transform() for a in scene if isinstance(a, unreal.PlayerStart)]
assert levels.save_current_level()
export_layout(start)
unreal.log('ORION_D10_ENGINEERING_SPINE_BAKED')
unreal.SystemLibrary.quit_editor()
