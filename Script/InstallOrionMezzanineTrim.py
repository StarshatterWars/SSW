"""Install the measured mezzanine trim and bake the live carrier layout."""
import json
from pathlib import Path
import sys
import unreal as u

root=Path(u.Paths.project_dir())
sys.path.insert(0,str(root/"Script"))

levels=u.get_editor_subsystem(u.LevelEditorSubsystem)
actors=u.get_editor_subsystem(u.EditorActorSubsystem)
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
asset_tools=u.AssetToolsHelpers.get_asset_tools()
rows=json.loads((root/"Saved/OrionLowerDeckQA/trim.json").read_text())
dest="/Game/Models/Orion/Decks/MezzanineTrim"
assert levels.load_level("/Game/ThirdPerson/Maps/OrionCentralCoreReview")
scene=actors.get_all_level_actors()
placements=[]
for row in rows:
    actor,=(a for a in scene if a.get_actor_label()==row["label"])
    component=actor.get_component_by_class(u.StaticMeshComponent)
    assert component and component.static_mesh, row["label"]
    source=component.static_mesh.get_path_name()
    assert source.startswith("/Engine/BasicShapes/Cube.") or source.startswith(dest+"/"), source
    material=component.get_material(0)
    collision=component.get_collision_profile_name()
    task=u.AssetImportTask()
    task.filename=str(root/"ArtSource/GameFBX/OrionDeck11/MezzanineTrim"/(row["asset"]+".fbx"))
    task.destination_path=dest
    task.destination_name=row["asset"]
    task.automated=True
    task.replace_existing=True
    task.save=True
    options=u.FbxImportUI()
    options.set_editor_property("import_mesh",True)
    options.set_editor_property("import_as_skeletal",False)
    options.set_editor_property("import_materials",False)
    options.set_editor_property("import_textures",False)
    options.static_mesh_import_data.set_editor_property("auto_generate_collision",False)
    task.options=options
    asset_tools.import_asset_tasks([task])
    mesh=assets.load_asset(f'{dest}/{row["asset"]}')
    assert isinstance(mesh,u.StaticMesh),row["asset"]
    if str(collision)!="NoCollision":
        body=mesh.get_editor_property("body_setup")
        body.set_editor_property("collision_trace_flag",u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        assert assets.save_loaded_asset(mesh,False),row["asset"]
    placements.append((row,actor,component,mesh,material,collision))
for row,actor,component,mesh,material,collision in placements:
    actor.set_actor_scale3d(u.Vector(1,1,1))
    actor.set_actor_rotation(u.Rotator(),True)
    ax,ay=row["anchor"]
    actor.set_actor_location(u.Vector(ax,ay,row["z"]),False,True)
    component.set_static_mesh(mesh)
    component.set_material(0,material)
    component.set_collision_profile_name(collision)
    center, extent=actor.get_actor_bounds(False)
    points=[p for triangle in row["triangles"] for p in triangle]
    assert abs(center.x-extent.x-min(p[0] for p in points))<.15,row["label"]
    assert abs(center.y-extent.y-min(p[1] for p in points))<.15,row["label"]
    assert abs(center.x+extent.x-max(p[0] for p in points))<.15,row["label"]
    assert abs(center.y+extent.y-max(p[1] for p in points))<.15,row["label"]
    assert abs(center.z+extent.z-row["z"])<.15,row["label"]
    u.log(f"ORION_MEZZANINE_TRIM_VERIFIED {row['label']} collision={collision}")
assert levels.save_current_level()
import SyncOrionMezzanineTrim
u.log("ORION_MEZZANINE_TRIM_BAKED")
