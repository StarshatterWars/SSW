"""Furnish the port and starboard lounges on Orion Decks 8 and 9."""
from pathlib import Path

import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion recreation lounge furnishings'
room_folder = FOLDER
ART = '/Game/ThirdPerson/OrionFleetPortraits'
PACK = '/Game/PoolArcadeAndBar/Meshes/'
SOURCE = Path(unreal.Paths.project_dir()) / 'ArtSource/Assets/Orion/FleetPortraits'
SHIP_NAMES = ('Courageous', 'Devastator', 'Falcon', 'Thunderbolt')

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
tools = unreal.AssetToolsHelpers.get_asset_tools()
edit = unreal.MaterialEditingLibrary
assert levels.load_level(MAP)
cube = assets.load_asset('/Engine/BasicShapes/Cube')
frame = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
lens = assets.load_asset('/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens')
bar_pack = '/Game/SciFiOrionMarsLivingQuarters/Meshes/StackKitchMeshes/'
shelf = assets.load_asset(bar_pack+'SM_StackingBox_B_Shelves')
games = {name: assets.load_asset(PACK+'SM_'+name) for name in
         ('Pool_Table','Pool_Rack','Pool_Cue_Stand','Arcade_Machine','Pinball_Machine',
          'Foosball','Poker_Table','Chair','Dartboard','Dartboard_Mount')}
assert cube and frame and lens and shelf and all(games.values())


def portrait_material(name):
    path = ART+'/M_FleetPortrait_'+name
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/(name+'.png'))
    task.destination_path = ART
    task.destination_name = 'T_FleetPortrait_'+name
    task.automated = True
    task.save = True
    tools.import_asset_tasks([task])
    texture = assets.load_asset(ART+'/T_FleetPortrait_'+name)
    assert texture,name
    material = tools.create_asset(path.rsplit('/',1)[1],ART,unreal.Material,unreal.MaterialFactoryNew())
    material.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
    sample = edit.create_material_expression(material,unreal.MaterialExpressionTextureSample,-240,0)
    sample.set_editor_property('texture',texture)
    assert edit.connect_material_property(sample,'RGB',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material


def spawn(cls,label,x,y,z,yaw=0):
    actor = actors.spawn_actor_from_class(cls,unreal.Vector(x*100,y*100,z*100),unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(room_folder))
    return actor


def fit(label,model,x,y,z,dx,dy,dz,collision=True,material=None):
    bounds = model.get_bounds()
    extent = bounds.box_extent
    scale = unreal.Vector(dx*50/extent.x,dy*50/extent.y,dz*50/extent.z)
    origin = bounds.origin
    actor = spawn(unreal.StaticMeshActor,label,x-origin.x*scale.x/100,
                  y-origin.y*scale.y/100,z-origin.z*scale.z/100)
    actor.set_actor_scale3d(scale)
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(model)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    if material:
        component.set_material(0,material)
    return actor


def caption(name,x,y,z):
    actor = spawn(unreal.TextRenderActor,'Fleet portrait caption '+name,x,y,z,180)
    text = actor.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(name.upper())
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    text.set_text_render_color(unreal.Color(210,226,234,255))
    text.set_world_size(11)


def lounge_light(label,x,y,ceiling):
    fit(label+' ceiling diffuser',cube,x,y,ceiling-.045,1.48,.58,.08,False,lens)
    actor = spawn(unreal.PointLight,label+' soft overhead light',x,y,ceiling-1.7)
    light = actor.get_component_by_class(unreal.PointLightComponent)
    light.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
    light.set_intensity(2600.)
    light.set_attenuation_radius(1050.)
    light.set_source_radius(35.)
    light.set_cast_shadows(False)


materials = {name:portrait_material(name) for name in SHIP_NAMES}
for actor in actors.get_all_level_actors():
    folder = str(actor.get_folder_path())
    if folder == FOLDER or folder.startswith(FOLDER+'/'):
        assert actors.destroy_actor(actor)
        continue
    label = actor.get_actor_label()
    if not label.startswith('Forward windows / ') or not label.endswith(('chair','table')):
        continue
    center, extent = actor.get_actor_bounds(False)
    if abs(abs(center.y)-18750) > 105:
        continue
    for x,floor in ((480.,28.25),(544.,18.30)):
        if abs((center.z-extent.z)/100-floor) > .06:
            continue
        side = -1 if center.y < 0 else 1
        point = actor.get_actor_location()
        if label.endswith('table') and abs(center.x-x*100) < 5:
            point.x += 240.
        elif label.endswith('chair') and any(abs(center.x-x*100-offset)<5 for offset in (-125,125,135)):
            toward = -1 if center.x < x*100 or abs(center.y)<18750 else 1
            point.x += (x+2.4)*100-center.x
            point.y += side*(187.5+toward*1.)*100-center.y
        else:
            continue
        actor.set_actor_location(point,False,False)
        break

for number,floor,x0,ceiling in ((8,28.25,464.,35.95),(9,18.30,528.,25.95)):
    for side,where in ((-1,'Port'),(1,'Starboard')):
        label = f'Deck {number} {where} lounge'
        room_folder = f'{FOLDER}/Deck {number}/{where} lounge'
        for offset in (8.,18.,26.):
            lounge_light(label,x0+offset,side*188.3,ceiling)
        for name,offset,y,width,depth,height in (
            ('Pool_Table',18.,183.6,2.64,1.48,.86),
            ('Pool_Cue_Stand',21.,184.1,.36,.31,1.32),
            ('Arcade_Machine',8.,192.7,.8,.79,1.86),
            ('Pinball_Machine',10.,192.7,.72,1.40,1.87),
            ('Foosball',13.,187.3,1.42,.78,1.03),
            ('Poker_Table',24.1,182.,1.65,1.65,.76),
            ('Chair',23.0,182.,.55,.55,.92),
            ('Chair',24.1,180.85,.55,.55,.92)):
            fit(f'{label} {name}',games[name],x0+offset,side*y,floor+height/2,width,depth,height)
        fit(label+' back bar shelving',shelf,x0+27.8,side*192.75,floor+1.06,1.48,.46,2.12)
        names = SHIP_NAMES[:2] if (number==8)==(side<0) else SHIP_NAMES[2:]
        for name,y in zip(names,(185.5,188.1)):
            x = x0+31.83
            fit('Fleet portrait frame '+name,cube,x,side*y,floor+1.78,.075,2.02,1.31,False,frame)
            fit('Fleet portrait '+name,cube,x-.046,side*y,floor+1.80,.020,1.83,1.14,False,materials[name])
            caption(name,x-.064,side*y,floor+1.18)

assert levels.save_current_level()
unreal.log('ORION_REC_LOUNGES_SAVED rooms=4 portraits=8')
