"""Export the reviewed Orion recovery geometry in carrier-centered UE centimeters."""
from pathlib import Path

import unreal


def main():
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    output = Path(unreal.Paths.project_dir()).resolve() / "ArtSource/Assets/Orion/Recovery"
    output.mkdir(parents=True, exist_ok=True)
    assert levels.load_level("/Game/ThirdPerson/Maps/OrionRecoveryBaySpawnReview")
    source = actors.get_all_level_actors()
    original_selection = actors.get_selected_level_actors()
    try:
        for side, sign in (("Starboard", 1), ("Port", -1)):
            shell = []
            doors = []
            for actor in source:
                label = actor.get_actor_label()
                lower = label.lower()
                if not actor.get_components_by_class(unreal.StaticMeshComponent):
                    continue
                if actor.get_editor_property("hidden"):
                    continue
                is_fixture = label.startswith(("Hanging SciFi Interior recovery", "Hanging fixture suspension"))
                if not label.startswith(side + " ") and not (
                    is_fixture and actor.get_actor_location().x * sign > 0
                ):
                    continue
                if any(word in lower for word in ("collision", "collider", "invisible", "trigger", "shield")):
                    continue
                if "transfer door leaf" in lower or "automatic personnel slider" in lower:
                    doors.append(actor)
                else:
                    origin, extent = actor.get_actor_bounds(False)
                    if "original orion wall and ribs" not in lower and (
                        origin.y - extent.y < -65000 or origin.y + extent.y > -35000
                    ):
                        unreal.log(f"Skipping out-of-bay geometry: {label} {origin} {extent}")
                        continue
                    shell.append(actor)
            assert len(shell) > 100 and len(doors) == 4, (side, len(shell), len(doors))
            filename = output / f"OrionRecovery{side}.fbx"
            export_geometry(actors, shell, filename)
            export_doors(actors, doors, output / f"OrionRecovery{side}Doors.fbx")
    finally:
        actors.set_selected_level_actors(original_selection)


def export_doors(actors, doors, filename):
    actors.set_selected_level_actors(doors)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    export_fbx(world, unreal.LevelExporterFBX(), filename, selected=True)


def export_geometry(actors, selection, filename):
    mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    merge = unreal.MergeStaticMeshActorsOptions()
    merge.set_editor_property("base_package_name", f"/Game/Models/Orion/Recovery/{filename.stem}")
    merge.set_editor_property("spawn_merged_actor", False)
    merge.set_editor_property("destroy_source_actors", False)
    settings = merge.get_editor_property("mesh_merging_settings")
    settings.set_editor_property("pivot_point_at_zero", True)
    settings.set_editor_property("merge_materials", False)
    settings.set_editor_property("merge_equivalent_materials", False)
    merge.set_editor_property("mesh_merging_settings", settings)
    temporary = []
    sources = []
    try:
        for actor in selection:
            if isinstance(actor, unreal.StaticMeshActor):
                sources.append(actor)
                continue
            for source in actor.get_components_by_class(unreal.StaticMeshComponent):
                asset = source.get_editor_property("static_mesh")
                if not asset or not source.is_visible():
                    continue
                transform = source.get_world_transform()
                copy = actors.spawn_actor_from_class(
                    unreal.StaticMeshActor, transform.translation, source.get_world_rotation(), True
                )
                temporary.append(copy)
                copy.set_actor_scale3d(transform.scale3d)
                component = copy.static_mesh_component
                component.set_static_mesh(asset)
                for slot, material in enumerate(source.get_materials()):
                    component.set_material(slot, material)
                sources.append(copy)
        mesh_editor.merge_static_mesh_actors(sources, merge)
    finally:
        actors.destroy_actors(temporary)
    path = merge.get_editor_property("base_package_name")
    mesh = unreal.load_asset(f"{path.rsplit('/', 1)[0]}/SM_{filename.stem}")
    assert mesh, path
    material_names = {material.get_name() for material in (
        mesh.get_material(index) for index in range(len(mesh.static_materials))
    ) if material}
    assert "M_RecoveryCeilingWhiteLens" in material_names, (filename, sorted(material_names))
    export_fbx(mesh, unreal.StaticMeshExporterFBX(), filename)
    assert unreal.get_editor_subsystem(unreal.EditorAssetSubsystem).save_loaded_asset(mesh)
    unreal.log(f"Exported {len(selection)} actors to {filename}")


def export_fbx(obj, exporter, filename, selected=False):
    options = unreal.FbxExportOption()
    options.set_editor_property("collision", False)
    options.set_editor_property("level_of_detail", False)
    task = unreal.AssetExportTask()
    task.object = obj
    task.exporter = exporter
    task.filename = str(filename)
    task.options = options
    task.automated = True
    task.prompt = False
    task.selected = selected
    task.replace_identical = True
    assert unreal.Exporter.run_asset_export_task(task), list(task.errors)
    assert filename.stat().st_size > 0


main()
