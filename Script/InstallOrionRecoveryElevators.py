"""Replace the two lower Fighter Transfer recovery rooms with the approved 90 x 60 m layout."""
from pathlib import Path
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.dont_write_bytecode = True
from OrionFighterTransferLayout import layout as transfer_layout

REVIEW = "/Game/ThirdPerson/Maps/OrionCentralCoreReview"
RUNTIME = "/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay"
FOLDER = u.Name("Lower fighter transfer deck")

def recovery_part(piece):
    return piece["name"].startswith(("Port ", "Starboard ")) and any(
        term in piece["name"] for term in ("recovery room", "recovery elevator",
        "recovery platform", "recovery deck ring", "recovery sidewall", "recovery end wall",
        "recovery roof", "recovery lift lower landing"))

def transforms(pieces, offset=0.0):
    for part in filter(recovery_part, pieces):
        pitch, roll = part["rotation"]
        x, y, z = part["center"]
        yield part["name"], part["kind"], u.Transform(
            location=u.Vector((x + offset) * 100, y * 100, z * 100),
            rotation=u.Rotator(pitch=pitch, roll=-roll), scale=u.Vector(*part["size"]))

def signature(t):
    return tuple(round(v, 2) for field, names in (
        (t.translation, ("x", "y", "z")), (t.scale3d, ("x", "y", "z")),
        (t.rotation, ("x", "y", "z", "w"))) for v in (getattr(field, n) for n in names))

assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
assert levels.load_level(REVIEW)
cube = assets.load_asset("/Engine/BasicShapes/Cube")
runtime = assets.load_asset(RUNTIME)
steel = assets.load_asset("/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionLaunchInstancedSteel")
wall = assets.load_asset("/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate")
assert all((cube, runtime, steel, wall))
old = list(transforms(transfer_layout()[0]))
# Set the expanded room aft of the bonded recovery-shell bulkhead at x=-374.4 m.
new = list(transforms(transfer_layout(shared_lifts=True)[0], offset=-36.0))
assert len([n for n, k, t in new if k == "lift" and t.scale3d.x == 90 and t.scale3d.y == 60]) == 2
old_names = {label for label, _, _ in old + new}
old_keys = {signature(t) for _, _, t in old + new}
mesh_groups = runtime.get_editor_property("mesh_groups")
old_platforms = {signature(t) for label, _, t in old if label.endswith("recovery elevator")}
new_platforms = {signature(t) for label, kind, t in new if kind == "lift"}
already = set()
for g in mesh_groups:
    if g.get_editor_property("mesh") == cube:
        already.update(signature(t) for t in g.get_editor_property("transforms"))
assert old_platforms <= already or new_platforms <= already, "Recovery platform geometry was not found in the live layout."

kept = []
for group in mesh_groups:
    if group.get_editor_property("mesh") == cube:
        current = group.get_editor_property("transforms")
        filtered = [t for t in current if signature(t) not in old_keys]
        if not filtered:
            continue
        if len(filtered) != len(current):
            group.set_editor_property("transforms", filtered)
    kept.append(group)

for actor in actors.get_all_level_actors():
    if actor.get_folder_path() == FOLDER and actor.get_actor_label() in old_names:
        assert actors.destroy_actor(actor)

for friendly, material in ((("deck", "lift"), steel), (("wall",), wall)):
    additions = []
    for label, kind, t in new:
        if kind not in friendly:
            continue
        additions.append(t)
        actor = actors.spawn_actor_from_class(u.StaticMeshActor, t.translation,
                                              u.MathLibrary.quat_rotator(t.rotation))
        actor.set_actor_label(label)
        actor.set_folder_path(FOLDER)
        actor.set_actor_scale3d(t.scale3d)
        actor.static_mesh_component.set_static_mesh(cube)
        actor.static_mesh_component.set_material(0, material)
        actor.static_mesh_component.set_collision_profile_name("BlockAll")
    if additions:
        group = u.OrionLaunchMeshGroup()
        group.set_editor_property("mesh", cube)
        group.set_editor_property("materials", [material])
        group.set_editor_property("transforms", additions)
        group.set_editor_property("walk_collision", True)
        group.set_editor_property("chase_row", -1)
        kept.append(group)

runtime.set_editor_property("mesh_groups", kept)
assert levels.save_current_level()
assert assets.save_loaded_asset(runtime, False)
u.log(f"ORION_RECOVERY_ELEVATORS_INSTALLED {len(new)} structural pieces, both 90 x 60 m platforms.")