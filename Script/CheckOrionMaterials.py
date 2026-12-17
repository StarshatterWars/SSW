"""Verify Orion instanced material permutations. Pass -FixOrionMaterials to save missing usage flags."""
from pathlib import Path
import json
import unreal as u

assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
write='-FixOrionMaterials' in u.SystemLibrary.get_command_line()
bases={}
slots=set()
missing=set()
flag='used_with_instanced_static_meshes'

def check(material):
    if not material:
        return
    source=material.get_path_name()
    if source in slots:
        return
    slots.add(source)
    while isinstance(material,u.MaterialInstanceConstant):
        material=material.get_editor_property('parent')
    if isinstance(material,u.Material) and material.get_path_name().startswith('/Game/'):
        bases[material.get_path_name()]=material

def inspect(item):
    mesh=item.get_editor_property('mesh')
    if not mesh:
        return
    overrides=item.get_editor_property('materials')
    for index,slot in enumerate(mesh.get_editor_property('static_materials')):
        mat=(overrides[index] if index<len(overrides) else None) or slot.material_interface
        if not mat:
            missing.add((mesh.get_path_name(),index))
        check(mat)

for group in layout.get_editor_property('mesh_groups'):
    inspect(group)
placements=list(layout.get_editor_property('officer_quarters'))
for ref in layout.get_editor_property('interior_sections'):
    section=ref.get_editor_property('asset')
    assert section
    placements.extend(section.get_editor_property('rooms'))
for room in placements:
    if room.get_editor_property('unfurnished'):
        continue
    props=room.get_editor_property('furnishings')
    cls=room.get_editor_property('room_class')
    if not props and cls:
        props=u.get_default_object(cls).get_editor_property('furnishings')
    for prop in props:
        inspect(prop)
# Runtime fixtures may also be attached by native actors outside the room data.
for name in (
    '/Game/Models/Orion/CommonRooms/M_OrionVendingNavy',
    '/Game/Models/Orion/CommonRooms/M_OrionVendingStatusCyan',
    '/Game/Models/Orion/Corridors/M_OrionCeilingLens_Emissive',
    '/Game/Models/Orion/Quarters/AmberGlass',
    '/Game/Models/Orion/Quarters/BrushedCap',
    '/Game/Models/Orion/Quarters/SlateLabel',
    '/Game/Models/Orion/RoomEquipment/M_OrionBlueUpholstery',
    '/Game/Models/Orion/RoomEquipment/M_OrionGraphite',
    '/Game/Models/Orion/RoomEquipment/M_OrionHeadCeramic',
    '/Game/Models/Orion/RoomEquipment/M_OrionTitanium',
    '/Game/Models/Zodiac/Interior/M_Zodiac_TerellianSatinTitanium',
    '/Game/PoolArcadeAndBar/Materials/M_Triangle_Rack_Wood',
    '/Game/VattalusAssets/Common/Materials/Screen/MI_Screen_01',
    '/Game/VattalusAssets/Common/Materials/Trimsheet/MI_Trimsheet_TransparentEmissive',
):
    obj=assets.load_asset(name)
    assert obj,name
    check(obj)
changed=[]
# The Zodiac parked in the launch bay uses Nanite on its interior trim.
trim=assets.load_asset('/Game/Models/Zodiac/Interior/M_Zodiac_TerellianSatinTitanium')
assert trim
if not trim.get_editor_property('used_with_nanite'):
    changed.append(trim.get_path_name())
    if write:
        trim.set_editor_property('used_with_nanite',True)
        u.MaterialEditingLibrary.recompile_material(trim)
        assert assets.save_loaded_asset(trim,False)
for path,mat in sorted(bases.items()):
    if not mat.get_editor_property(flag):
        changed.append(path)
        if write:
            mat.set_editor_property(flag,True)
            u.MaterialEditingLibrary.recompile_material(mat)
            assert assets.save_loaded_asset(mat,False),path
report=dict(interfaces=len(slots),parents=len(bases),missing_slots=sorted(missing),required=changed)
(Path(u.Paths.project_saved_dir())/('OrionMaterialsApplied.json' if write else 'OrionMaterialsCheck.json')).write_text(json.dumps(report,indent=2))
u.log(f'ORION_MATERIALS interfaces={len(slots)} parents={len(bases)} empty={len(missing)} changes={len(changed)}')
assert write or not changed,changed
