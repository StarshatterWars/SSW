"""Mirror the authored Deck 13 service wing and sync just that wing to live Orion."""
import re
from pathlib import Path

import unreal

assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level("/Game/ThirdPerson/Maps/OrionCentralCoreReview")
layout = assets.load_asset("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay")
scene = actors.get_all_level_actors()
source_folder = "Orion installed deck packs/Deck 13"
port_folder = "Orion Deck 13 mirrored shops"
source = [actor for actor in scene if str(actor.get_folder_path()) == source_folder]
assert sum(isinstance(actor, unreal.OrionOfficerQuarters) for actor in source) == 3
assert any(actor.get_actor_label() == "Deck 13 port shop welded floor" for actor in scene)
for actor in scene:
    if str(actor.get_folder_path()) == port_folder:
        assert actors.destroy_actor(actor)

def reflect_position(point):
    return unreal.Vector(point.x, -point.y, point.z)

def reflect(transform, room=False, geometry=False):
    rot = transform.rotation.rotator()
    return unreal.Transform(location=reflect_position(transform.translation),
        rotation=unreal.Rotator(roll=-rot.roll, pitch=rot.pitch, yaw=(180 if room else 0)-rot.yaw),
        scale=unreal.Vector(transform.scale3d.x,
            -transform.scale3d.y if geometry else transform.scale3d.y, transform.scale3d.z))

def same_position(a, b):
    return (a-b).length() < .2

def mirrored_label(label):
    return re.sub(r"D13-S-0([123])", lambda match: "D13-P-0" + str(int(match[1]) + 3), label)

groups = list(layout.get_editor_property("mesh_groups"))
quarters = list(layout.get_editor_property("officer_quarters"))
doors = list(layout.get_editor_property("crew_bulkhead_doors"))
lights = list(layout.get_editor_property("lights"))
signs = list(layout.get_editor_property("interior_signs"))

for actor in source:
    label = actor.get_actor_label()
    pose = actor.get_actor_transform()
    if isinstance(actor, unreal.OrionLaunchFloorPanels):
        original = actor.get_editor_property("panels")
        mesh = original.get_editor_property("static_mesh")
        mats = [original.get_material(i) for i in range(len(mesh.get_editor_property("static_materials")))]
        transforms = [original.get_instance_transform(i, True) for i in range(original.get_instance_count())]
        transforms = [t for t in transforms if 54500 < t.translation.x < 66600 and 10600 < t.translation.y < 14501]
        if not transforms:
            continue
        mirrored = [reflect(t, geometry=True) for t in transforms]
        clone = actors.spawn_actor_from_class(unreal.OrionLaunchFloorPanels, unreal.Vector())
        panels = clone.get_editor_property("panels")
        panels.set_static_mesh(mesh)
        for i, mat in enumerate(mats):
            panels.set_material(i, mat)
        collision = original.get_collision_profile_name()
        panels.set_collision_profile_name(collision)
        panels.add_instances(mirrored, False)
        walk = str(collision) != "NoCollision"
        for placements in (transforms, mirrored):
            for group in groups:
                if group.get_editor_property("mesh") != mesh or list(group.get_editor_property("materials")) != mats:
                    continue
                old = group.get_editor_property("transforms")
                group.set_editor_property("transforms",[t for t in old if not any(
                    same_position(t.translation,n.translation) and (t.scale3d-n.scale3d).length() < .01
                    for n in placements)])
            group = unreal.OrionLaunchMeshGroup()
            group.set_editor_property("mesh", mesh)
            group.set_editor_property("materials", mats)
            group.set_editor_property("transforms", placements)
            group.set_editor_property("walk_collision", walk)
            groups.append(group)
    elif isinstance(actor, (unreal.OrionOfficerQuarters, unreal.PersonnelSlidingDoor,
                            unreal.PointLight, unreal.TextRenderActor)):
        reflected = reflect(pose, room=isinstance(actor, (unreal.OrionOfficerQuarters, unreal.PersonnelSlidingDoor)))
        clone = actors.duplicate_actor(actor)
        assert clone and clone.set_actor_transform(reflected, False, True)
        if isinstance(actor, unreal.OrionOfficerQuarters):
            for t in (pose, reflected):
                quarters = [p for p in quarters if not same_position(p.get_editor_property("transform").translation,t.translation)]
                part = unreal.OrionQuartersPlacement()
                part.set_editor_property("room_class", actor.get_class())
                part.set_editor_property("transform", t)
                part.set_editor_property("furnishings", actor.get_editor_property("furnishings"))
                quarters.append(part)
        elif isinstance(actor, unreal.PersonnelSlidingDoor):
            for t in (pose, reflected):
                doors = [entry for entry in doors if not same_position(entry.translation,t.translation)]
                doors.append(t)
        elif isinstance(actor, unreal.PointLight):
            for t in (pose, reflected):
                lights = [entry for entry in lights if not same_position(entry.get_editor_property("position"),t.translation)]
                light = unreal.OrionLaunchLight()
                light.set_editor_property("position",t.translation)
                light.set_editor_property("intensity",actor.get_component_by_class(unreal.PointLightComponent).get_editor_property("intensity"))
                light.set_editor_property("radius",actor.get_component_by_class(unreal.PointLightComponent).get_editor_property("attenuation_radius"))
                lights.append(light)
        else:
            text = mirrored_label(str(actor.text_render.get_editor_property("text")))
            clone.text_render.set_text(text)
            signs = [sign for sign in signs if not same_position(sign.get_editor_property("transform").translation,reflected.translation)]
            sign = unreal.OrionInteriorSign()
            sign.set_editor_property("transform",reflected)
            sign.set_editor_property("text",text)
            sign.set_editor_property("size",actor.text_render.get_editor_property("world_size"))
            signs.append(sign)
    else:
        continue
    clone.set_actor_label(mirrored_label(label))
    clone.set_folder_path(unreal.Name(port_folder))

layout.set_editor_property("mesh_groups",[g for g in groups if g.get_editor_property("transforms")])
layout.set_editor_property("officer_quarters",quarters)
layout.set_editor_property("crew_bulkhead_doors",doors)
layout.set_editor_property("lights",lights)
layout.set_editor_property("interior_signs",signs)
assert levels.save_current_level()
assert assets.save_loaded_asset(layout, False)
unreal.log("ORION_DECK13_MIRRORED_SHOPS_SAVED")
unreal.SystemLibrary.quit_editor()
