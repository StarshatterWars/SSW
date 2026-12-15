"""Bake the donor outfit into standalone skinned garments for Orion NPCs."""
import unreal as u

assets = u.EditorAssetLibrary
geo = u.GeometryScript_AssetUtils
src = '/Game/Outfits/Shirt_Combat_Pants_Cargo/Shirt_Combat_Pants_Cargo/Mesh/'
dst = '/Game/OrionWardrobe/Equipment/'

def read(mesh):
    dynamic, result = geo.copy_mesh_from_skeletal_mesh(mesh, u.DynamicMesh(),
        u.GeometryScriptCopyMeshFromAssetOptions(), u.GeometryScriptMeshReadLOD())
    assert result == u.GeometryScriptOutcomePins.SUCCESS, mesh.get_name()
    return dynamic

def save(dynamic, target):
    options = u.GeometryScriptCopyMeshToAssetOptions()
    options.bone_hierarchy_mismatch_handling = u.GeometryScriptBoneHierarchyMismatchHandling.CREATE_NEW_REFERENCE_SKELETON
    _, result = geo.copy_mesh_to_skeletal_mesh(dynamic, target, options,
                                              u.GeometryScriptMeshWriteLOD())
    assert result == u.GeometryScriptOutcomePins.SUCCESS
    # Keep weights on the major joints that remain evaluated on lower MetaHuman LODs.
    mod = u.SkinWeightModifier()
    assert mod.set_skeletal_mesh(target)
    main = {'root', 'pelvis', 'neck_01', 'neck_02', 'head'} | {'spine_%02d' % i for i in range(1, 6)}
    main.update(j + '_' + side for side in ('l','r') for j in
                ('clavicle','upperarm','lowerarm','hand','thigh','calf','foot','ball'))
    sk = u.SkeletonModifier()
    assert sk.set_skeletal_mesh(target)
    parents = {}
    for name in mod.get_all_bone_names():
        bone = name
        while str(bone) not in main:
            bone = sk.get_parent_name(bone)
            assert str(bone) != 'None', name
        parents[name] = bone
    for i in range(mod.get_num_vertices()):
        weights = {}
        for name, value in mod.get_vertex_weights(i).items():
            parent = parents[name]
            weights[parent] = weights.get(parent, 0.) + value
        assert mod.set_vertex_weights(i, weights, True)
    assert mod.commit_weights_to_skeletal_mesh()
    assert assets.save_loaded_asset(target, False)
    u.log('DUTY FIT ' + target.get_name())

def output(original, name):
    return u.load_asset(dst + name) if assets.does_asset_exist(dst + name) else assets.duplicate_asset(src + original, dst + name)

body = read(u.load_asset(src + 'Male_BodyShape'))
shirt = read(u.load_asset(src + 'SKM_Shirt_Combat'))
u.GeometryScript_BoneWeights.transfer_bone_weights_from_mesh(body, shirt)
# Add ease across the upper chest where the broadest body clips on seated poses.
for i in range(u.GeometryScript_MeshQueries.get_vertex_count(shirt)):
    p, ok = u.GeometryScript_MeshQueries.get_vertex_position(shirt, i)
    if ok and abs(p.y) > 3 and abs(p.x) < 22:
        ease = max(0., min(1., (p.z-116)/16, (155-p.z)/9, (22-abs(p.x))/7, (abs(p.y)-3)/6))
        p.y += (3.5 if p.y > 0 else -3.0) * ease
        p.z += 1.4 * ease
        u.GeometryScript_MeshEdits.set_vertex_position(shirt, i, p, True)
save(shirt, output('SKM_Shirt_Combat', 'SKM_OrionCrewShirt'))

pants = read(u.load_asset(src + 'SKM_Pants_Cargo'))
u.GeometryScript_BoneWeights.transfer_bone_weights_from_mesh(body, pants)
save(pants, output('SKM_Pants_Cargo', 'SKM_OrionCrewPants'))

# The Fab download ships the body mask separately from the Unreal outfit.
import os
from pathlib import Path
source = Path(os.environ['LOCALAPPDATA']) / 'com.epicgames.eglv2/FabLibrary'
mask_path = next(source.glob('Shirt Combat Pants - Metahuman-*/textures/Textures/Body_Mask/DG_BodyShapeA_BodyMask_Jacket_Pants.png'))
tools = u.AssetToolsHelpers.get_asset_tools()
task = u.AssetImportTask()
task.filename = str(mask_path)
task.destination_path = dst.rstrip('/')
task.automated = True
task.replace_existing = True
task.save = True
tools.import_asset_tasks([task])
mask = u.load_asset(dst + mask_path.stem)
mask.set_editor_property('srgb', False)
mask.set_editor_property('compression_settings', u.TextureCompressionSettings.TC_GRAYSCALE)
assert assets.save_loaded_asset(mask, False)
lib = u.MaterialEditingLibrary
name = 'M_OrionDutySkin'
mat = (u.load_asset(dst + name) if assets.does_asset_exist(dst + name) else
       tools.create_asset(name, dst.rstrip('/'), u.Material, u.MaterialFactoryNew()))
lib.delete_all_material_expressions(mat)
lib.set_base_material_usage(mat, u.MaterialUsage.MATUSAGE_SKELETAL_MESH)
mat.set_editor_property('blend_mode', u.BlendMode.BLEND_MASKED)
for row, (suffix, prop, sampler) in enumerate([
        ('BC', 'BASE_COLOR', 'COLOR'), ('N', 'NORMAL', 'NORMAL'), ('Mask', 'OPACITY_MASK', 'LINEAR_GRAYSCALE')]):
    node = lib.create_material_expression(mat, u.MaterialExpressionTextureSampleParameter2D, -460, row * 310)
    node.set_editor_property('parameter_name', 'Duty' + suffix)
    tex = mask if suffix == 'Mask' else u.load_asset('/Game/OrionWardrobe/Assembled/MH_OrionPilotUtility/Body/Baked/T_Body_' + suffix)
    node.set_editor_property('texture', tex)
    node.set_editor_property('sampler_type', getattr(u.MaterialSamplerType, 'SAMPLERTYPE_' + sampler))
    assert lib.connect_material_property(node, 'R' if suffix == 'Mask' else '', getattr(u.MaterialProperty, 'MP_' + prop))
lib.recompile_material(mat)
assert assets.save_loaded_asset(mat, False)
mod = u.SkinWeightModifier()
assert mod.set_skeletal_mesh(u.load_asset(dst + 'SKM_OrionCrewShirt'))
moving = sum(1 for i in range(mod.get_num_vertices()) if any(str(b) != 'root' for b in mod.get_vertex_weights(i).keys()))
assert moving > .98 * mod.get_num_vertices()
u.log('DUTY FIT shirt weighted vertices: ' + str(moving))
