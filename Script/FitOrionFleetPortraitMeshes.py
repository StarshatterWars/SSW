"""Mount the actual fleet renders on flat, properly framed meshes in the four rec lounges."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout

ART = '/Game/ThirdPerson/OrionFleetPortraits'
# Square pixels and generous margins around each ship in the 1024 x 640 renders.
CROP = {'Courageous': (265, 168, 640, 400), 'Devastator': (257, 158, 648, 405),
        'Falcon': (240, 160, 768, 480), 'Thunderbolt': (193, 155, 768, 480)}
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
edit = unreal.MaterialEditingLibrary
plane = assets.load_asset('/Engine/BasicShapes/Plane')
assert plane

for ship, (left, top, width, height) in CROP.items():
    material = assets.load_asset(f'{ART}/M_FleetPortrait_{ship}')
    texture = assets.load_asset(f'{ART}/T_FleetPortrait_{ship}')
    assert material and texture
    edit.delete_all_material_expressions(material)
    material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property('used_with_nanite', True)
    uv = edit.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate, -620, 0)
    uv.set_editor_property('u_tiling', width / 1024)
    uv.set_editor_property('v_tiling', height / 640)
    offset = edit.create_material_expression(material, unreal.MaterialExpressionConstant2Vector, -620, 120)
    offset.set_editor_property('r', left / 1024)
    offset.set_editor_property('g', top / 640)
    crop = edit.create_material_expression(material, unreal.MaterialExpressionAdd, -430, 0)
    assert edit.connect_material_expressions(uv, '', crop, 'A')
    assert edit.connect_material_expressions(offset, '', crop, 'B')
    sample = edit.create_material_expression(material, unreal.MaterialExpressionTextureSample, -230, 0)
    sample.set_editor_property('texture', texture)
    assert edit.connect_material_expressions(crop, '', sample, 'UVs')
    exposure = edit.create_material_expression(material, unreal.MaterialExpressionMultiply, 0, 0)
    exposure.set_editor_property('const_b', 2.1)
    assert edit.connect_material_expressions(sample, 'RGB', exposure, 'A')
    assert edit.connect_material_property(exposure, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material, False)

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
rooms = [a for a in scene if isinstance(a, unreal.OrionOfficerQuarters)
         and a.get_class().get_name() == 'BP_OrionRecLounge_C']
assert len(rooms) == 4
bounds = plane.get_bounds()
rotation = unreal.MathLibrary.make_rotation_from_axes(unreal.Vector(0,1,0),unreal.Vector(0,0,-1),unreal.Vector(-1,0,0))

def mount_portraits(room):
    props = list(room.get_editor_property('furnishings'))
    count = 0
    for i, p in enumerate(props):
        materials = p.get_editor_property('materials')
        if not materials or not materials[0] or not materials[0].get_name().startswith('M_FleetPortrait_'):
            continue
        count += 1
        mesh = p.get_editor_property('mesh')
        if mesh == plane:
            continue
        old = p.get_editor_property('transform')
        original = mesh.get_bounds()
        center = old.transform_location(original.origin)
        center.x -= abs(old.scale3d.x) * original.box_extent.x
        scale = unreal.Vector(abs(old.scale3d.y) * original.box_extent.y / bounds.box_extent.x,
                              abs(old.scale3d.z) * original.box_extent.z / bounds.box_extent.y, 1)
        oriented = unreal.Transform(rotation=rotation, scale=scale)
        p.set_editor_property('mesh', plane)
        p.set_editor_property('transform', unreal.Transform(location=center - oriented.transform_location(bounds.origin),
                                                              rotation=rotation, scale=scale))
        props[i] = p
    if count:
        room.modify()
        room.set_editor_property('furnishings', props)
    return count

counts = sum(mount_portraits(room) for room in rooms)
assert counts == 8, counts
for room in rooms:
    room.rebuild_furnishings()
defaults = unreal.get_default_object(rooms[0].get_class())
if mount_portraits(defaults):
    assert assets.save_asset('/Game/Models/Orion/Quarters/BP_OrionRecLounge', False)
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_FLEET_PORTRAITS_MOUNTED rooms={len(rooms)} portraits={counts}')
