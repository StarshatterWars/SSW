"""Add low-level luminous guides and dim existing corridor fixtures."""
import re
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion corridor floor lighting'
PATH = '/Game/ThirdPerson/OrionWayfinding'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level(MAP)
plane = assets.load_asset('/Engine/BasicShapes/Plane')
assert plane

def lens_material(name, color):
    path = f'{PATH}/{name}'
    material = assets.load_asset(path) if assets.does_asset_exist(path) else None
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, PATH, unreal.Material, unreal.MaterialFactoryNew())
        material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        library = unreal.MaterialEditingLibrary
        glow = library.create_material_expression(material, unreal.MaterialExpressionConstant3Vector, -250, 0)
        glow.set_editor_property('constant', unreal.LinearColor(*color, 1.0))
        assert library.connect_material_property(glow, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        library.recompile_material(material)
        assert assets.save_loaded_asset(material)
    return material

def charcoal_material():
    name = 'M_OrionCorridorCeilingCharcoal'
    path = f'{PATH}/{name}'
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, PATH, unreal.Material, unreal.MaterialFactoryNew())
    library = unreal.MaterialEditingLibrary
    base = library.create_material_expression(material, unreal.MaterialExpressionConstant3Vector, -280, 0)
    base.set_editor_property('constant', unreal.LinearColor(.025,.032,.041,1.))
    assert library.connect_material_property(base, '', unreal.MaterialProperty.MP_BASE_COLOR)
    for value, prop in ((.82,unreal.MaterialProperty.MP_ROUGHNESS), (.14,unreal.MaterialProperty.MP_METALLIC)):
        node = library.create_material_expression(material, unreal.MaterialExpressionConstant, -280, 110)
        node.set_editor_property('r',value)
        assert library.connect_material_property(node, '', prop)
    library.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material

charcoal = charcoal_material()
normal_guide = lens_material('M_OrionCorridorGuideNormal', (.55, .58, .62))
yellow_guide = lens_material('M_OrionCorridorGuideYellow', (1.55, .84, .055))
red_guide = lens_material('M_OrionCorridorGuideRed', (1.48, .035, .022))
ceiling_lens = lens_material('M_OrionCorridorDimCeiling', (.20, .24, .29))
channel_lens = lens_material('M_OrionCorridorCeilingChannel', (.44, .52, .63))
route_name = re.compile(
    r'(?:corridor|passage|hallway|catwalk|concourse|crossover|aisle|connector|circulation|'
    r'crew junction|switchback link|stair bypass)')
floor_name = re.compile(r'\b(?:floor|deck|aisle|crossover)\b')
skip = re.compile(r'ceiling|roof|wall|door|glass|sign|light|(?:floor|ceiling) tile|fighter|launch runway')

def route(actor, label):
    center, extent = actor.get_actor_bounds(False)
    x,y,z = center.x,center.y,center.z+extent.z
    if re.search(r'forward windows / (port|starboard) deck [12] deck slab', label):
        return x, 17675. if y>0 else -17675., z, True, extent.x,150.
    if not (route_name.search(label) and floor_name.search(label)) or skip.search(label):
        return None
    along_x = extent.x >= extent.y
    length, width = (extent.x,extent.y) if along_x else (extent.y,extent.x)
    if length < 150 or width < 55 or extent.z > 40:
        return None
    return x,y,z,along_x,length,width

def ceiling_channel(x,y,z,along_x,length):
    rotation = unreal.Rotator(roll=180)
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,unreal.Vector(x,y,z),rotation)
    actor.set_actor_label('Corridor center lighting channel')
    actor.set_folder_path(unreal.Name(FOLDER))
    width = .072
    actor.set_actor_scale3d(unreal.Vector(length/100,width,1.) if along_x
                            else unreal.Vector(width,length/100,1.))
    mesh = actor.static_mesh_component
    mesh.set_static_mesh(plane)
    mesh.set_material(0,channel_lens)
    mesh.set_collision_profile_name('NoCollision')
    mesh.set_cast_shadow(False)

routes = set()
ceiling_runs = set()
dimmed = 0
for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)
        continue
    label = actor.get_actor_label().lower()
    if isinstance(actor,unreal.PointLight) and ('light' in label or 'fixture' in label):
        if route_name.search(label) or label.startswith('bridge lift route light'):
            component = actor.get_component_by_class(unreal.PointLightComponent)
            component.set_intensity(min(component.get_editor_property('intensity'), 235.))
            dimmed += 1
    if not isinstance(actor,unreal.StaticMeshActor):
        continue
    if label == 'corridor center ceiling strip':
        actor.static_mesh_component.set_material(0,ceiling_lens)
    if (route_name.search(label) and re.search(r'\b(?:ceiling|roof)\b',label)
            and not re.search(r'strip|fixture|light|pipe|cable|conduit',label)):
        component = actor.static_mesh_component
        for i in range(component.get_num_materials()):
            material = component.get_material(i)
            if material and not re.search(r'glass|lens|emissive',material.get_name(),re.IGNORECASE):
                component.set_material(i,charcoal)
        center,extent = actor.get_actor_bounds(False)
        half = max(extent.x,extent.y)
        if half > 150 and min(extent.x,extent.y) > 55 and extent.z < 40:
            ceiling_runs.add((center.x,center.y,center.z-extent.z-.9,extent.x >= extent.y,2*half-35))
    candidate = route(actor,label)
    if candidate:
        routes.add(candidate)

section_names = set()
for x,y,z,along_x,half,width in sorted(routes):
    axis = 'X' if along_x else 'Y'
    name = f'Corridor_{x:.0f}_{y:.0f}_{z:.0f}_{axis}_{2*half:.0f}_{2*width:.0f}'
    assert name not in section_names, name
    section_names.add(name)
    actor = actors.spawn_actor_from_class(unreal.OrionCorridorSectionActor,
        unreal.Vector(x,y,z),unreal.Rotator(yaw=0 if along_x else 90))
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(FOLDER))
    section = unreal.OrionCorridorSection()
    section.set_editor_property('section_id',unreal.Name(name))
    section.set_editor_property('length',2*half-35.)
    section.set_editor_property('width',2*width)
    section.set_editor_property('use_existing_structure',True)
    section.set_editor_property('normal_guide',normal_guide)
    section.set_editor_property('yellow_guide',yellow_guide)
    section.set_editor_property('red_guide',red_guide)
    actor.set_editor_property('section',section)
    actor.rebuild_section()
    assert actor.get_editor_property('deck_guides').get_instance_count()==2
    assert actor.get_editor_property('deck_and_walls').get_instance_count()==0

for run in sorted(ceiling_runs):
    ceiling_channel(*run)
assert len(routes)>45 and dimmed>20 and len(ceiling_runs)>20,(len(routes),dimmed,len(ceiling_runs))
assert levels.save_current_level()
unreal.log(f'ORION_CORRIDOR_GUIDES_SAVED runs={len(routes)} strips={len(routes)*2} overhead_dimmed={dimmed} ceiling_channels={len(ceiling_runs)}')
