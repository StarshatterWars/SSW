"""Replace the verified forward Deck 11 spine with the Blender slab."""
from pathlib import Path
import sys
import unreal

script_dir = Path(__file__).resolve().parent
sys.path.insert(0, str(script_dir))
from ExportOrionLaunchLayout import export_layout

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
destination = '/Game/Models/Orion/Decks'
name = 'Orion_D11_ForwardSpine_Floor'
source = script_dir.parent / 'ArtSource/Assets/Orion/Decks' / (name+'.fbx')
materials = '/Game/SciFiOrionMarsLivingQuarters/Materials/FloorCeilMaterials/'
assert source.is_file()

options = unreal.FbxImportUI()
options.set_editor_property('automated_import_should_detect_type', False)
options.set_editor_property('mesh_type_to_import', unreal.FBXImportType.FBXIT_STATIC_MESH)
options.set_editor_property('import_materials', False)
options.set_editor_property('import_textures', False)
options.static_mesh_import_data.set_editor_property('auto_generate_collision', False)
task = unreal.AssetImportTask()
for field, value in dict(filename=str(source), destination_path=destination, automated=True,
                         replace_existing=True, save=False, options=options).items():
    task.set_editor_property(field, value)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
mesh = assets.load_asset(f'{destination}/{name}')
assert mesh
bounds = mesh.get_bounds()
assert abs(bounds.box_extent.x-7000) < 1 and abs(bounds.box_extent.y-300) < 1, bounds
assert abs(bounds.box_extent.z-16.499) < .1, bounds
mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
mesh_editor.remove_collisions(mesh)

slots = mesh.get_editor_property('static_materials')
bindings = {
    'Orion_Floor_Tile': materials+'MI_FloorPanel3A_Inst',
    'Orion_Ceiling_Tile': materials+'MI_BedroomCeilin-3_Part_1',
    'Orion_Slab_Edge': '/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel',
}
assert len(slots) == len(bindings), slots
for index, slot in enumerate(slots):
    material = assets.load_asset(bindings[str(slot.get_editor_property('imported_material_slot_name'))])
    assert material
    mesh.set_material(index, material)
assert assets.save_loaded_asset(mesh, False)

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors()
          if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
aft, fore = 55100., 69100.
top = -234.1747139
folder = 'Orion Deck 11 straight entrance'
glazing = {a.get_path_name() for a in actors.get_all_level_actors() if
           a.get_actor_label().lower().endswith(('aft walkway glass','catwalk glass','aft walkway bridge guard'))
           and not a.get_editor_property('hidden')}
assert len(glazing) == 26, glazing
intervals = []
for actor in actors.get_all_level_actors():
    if actor.get_actor_label() == 'Forward spine slab collision':
        assert actors.destroy_actor(actor)
        continue
    if not isinstance(actor, unreal.StaticMeshActor) or actor.get_editor_property('hidden'):
        continue
    label = actor.get_actor_label()
    center, e = actor.get_actor_bounds(False)
    lo, hi = center.x-e.x, center.x+e.x
    if label == name:
        assert actors.destroy_actor(actor)
        intervals.append((aft,fore))
        continue
    if (label not in ('Deck 11 continuous floor','Six-tile continuous deck')
            or hi <= aft+.05 or lo >= fore-.05):
        continue
    assert abs(center.z+e.z-top)<.1 and abs(center.y)<.1 and abs(e.y-300)<.1, label
    intervals.append((max(aft,lo),min(fore,hi)))
    for left,right in ((lo,aft),(fore,hi)):
        left,right = max(left,lo),min(right,hi)
        if right-left < .05:
            continue
        part = actors.spawn_actor_from_class(unreal.StaticMeshActor,
                unreal.Vector((left+right)/2,center.y,center.z))
        part.set_actor_label(label)
        part.set_folder_path(actor.get_folder_path())
        part.set_actor_scale3d(unreal.Vector((right-left)/100,2*e.y/100,2*e.z/100))
        part.static_mesh_component.set_static_mesh(actor.static_mesh_component.static_mesh)
        part.static_mesh_component.set_material(0,actor.static_mesh_component.get_material(0))
        part.static_mesh_component.set_collision_profile_name('BlockAll')
    assert actors.destroy_actor(actor)

edge = aft
for lo,hi in sorted(intervals):
    assert lo <= edge+.05, (edge,lo)
    edge = max(edge,hi)
assert abs(edge-fore)<.05, edge
location = unreal.Vector((aft+fore)/2,0,top-bounds.box_extent.z)-bounds.origin
floor = actors.spawn_actor_from_class(unreal.StaticMeshActor,location)
floor.set_actor_label(name)
floor.set_folder_path(unreal.Name(folder))
component = floor.static_mesh_component
component.set_static_mesh(mesh)
component.set_collision_profile_name('NoCollision')
# Use the same simple collision geometry as the neighboring baked carrier floor.
cube = assets.load_asset('/Engine/BasicShapes/Cube')
assert cube
for left in range(int(aft), int(fore), 1200):
    right = min(left+1200, fore)
    proxy = actors.spawn_actor_from_class(unreal.StaticMeshActor,
            unreal.Vector((left+right)/2,0,top-12))
    proxy.set_actor_label('Forward spine slab collision')
    proxy.set_folder_path(unreal.Name(folder))
    proxy.set_actor_scale3d(unreal.Vector((right-left)/100,6,.24))
    proxy.static_mesh_component.set_static_mesh(cube)
    proxy.static_mesh_component.set_collision_profile_name('BlockAll')
    proxy.set_editor_property('hidden', True)
assert glazing <= {a.get_path_name() for a in actors.get_all_level_actors()}
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_D11_FBX_INSTALLED interval={aft}-{fore} top={top} glazing={len(glazing)}')
