"""Expand Orion's rec decks with arcade, pool, air hockey and poker areas."""
from math import atan2, cos, degrees, radians, sin
from pathlib import Path
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion recreation games'
PACK = '/Game/PoolArcadeAndBar'
ART = '/Game/ThirdPerson/OrionRecreation'
card_source = Path(unreal.Paths.project_dir())/'ArtSource/Assets/Orion/Recreation'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
tools = unreal.AssetToolsHelpers.get_asset_tools()
edit = unreal.MaterialEditingLibrary
assert levels.load_level(MAP)

mesh_names = ('Arcade_Machine','Pinball_Machine','Pool_Table','Pool_Cue_Stand','Poker_Table',
              'Chair','Airhockey_Table','Airhockey_Paddle','Airhockey_Disc',
              'Poker_Chip_Stack_01','Poker_Chip_Stack_03')
meshes = {name: assets.load_asset(PACK+'/Meshes/SM_'+name) for name in mesh_names}
arcade_variant = assets.load_asset(PACK+'/Materials/M_Arcade_Cabinet_Inst')
pinball_variant = assets.load_asset(PACK+'/Materials/M_Pinball_Machine_02_Inst')
plane = assets.load_asset('/Engine/BasicShapes/Plane')
assert all(meshes.values()) and arcade_variant and pinball_variant and plane


def card_material(name):
    path = ART+'/M_'+name
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    task = unreal.AssetImportTask()
    task.filename = str(card_source/(name+'.png'))
    task.destination_path = ART
    task.destination_name = 'T_'+name
    task.automated = True
    task.save = True
    tools.import_asset_tasks([task])
    texture = assets.load_asset(ART+'/T_'+name)
    assert texture,name
    material = tools.create_asset('M_'+name,ART,unreal.Material,unreal.MaterialFactoryNew())
    sample = edit.create_material_expression(material,unreal.MaterialExpressionTextureSample,-260,0)
    sample.set_editor_property('texture',texture)
    assert edit.connect_material_property(sample,'RGB',unreal.MaterialProperty.MP_BASE_COLOR)
    roughness = edit.create_material_expression(material,unreal.MaterialExpressionConstant,-260,210)
    roughness.set_editor_property('r',.7)
    assert edit.connect_material_property(roughness,'',unreal.MaterialProperty.MP_ROUGHNESS)
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material)
    return material


cards = {name:card_material(name) for name in ('CardBack','CardAce','CardQueen')}
rooms = ((8,28.25,464.),(9,18.30,528.))
former_games = {'Pool_Table','Pool_Cue_Stand','Arcade_Machine','Pinball_Machine','Foosball','Poker_Table','Chair'}
for actor in actors.get_all_level_actors():
    folder = str(actor.get_folder_path())
    label = actor.get_actor_label()
    component=actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh=component.get_editor_property('static_mesh') if component else None
    if folder.startswith(FOLDER+'/') or (
            folder.startswith('Orion recreation lounge furnishings/') and mesh
            and mesh.get_name().removeprefix('SM_') in former_games):
        assert actors.destroy_actor(actor)
    elif isinstance(actor,unreal.StaticMeshActor) and label.startswith('Forward windows / '):
        if not label.endswith((' chair',' table')):
            continue
        origin,extent = actor.get_actor_bounds(False)
        if any(x0<origin.x/100<x0+32 and 181<abs(origin.y/100)<192
               and abs((origin.z-extent.z)/100-floor)<.09 for _,floor,x0 in rooms):
            assert actors.destroy_actor(actor)


def place(label,model,x,y,z,dimensions,yaw=0,collision=True,material=None):
    bounds=model.get_bounds()
    scale=unreal.Vector(*(size*50/extent if extent>0 else 1. for size,extent in
                         zip(dimensions,(bounds.box_extent.x,bounds.box_extent.y,bounds.box_extent.z))))
    offset=unreal.Vector(bounds.origin.x*scale.x,bounds.origin.y*scale.y,bounds.origin.z*scale.z)
    offset=unreal.MathLibrary.rotate_angle_axis(offset,yaw,unreal.Vector(0,0,1))
    center=unreal.Vector(x*100,y*100,z*100+bounds.box_extent.z*scale.z)
    actor=actors.spawn_actor_from_class(unreal.StaticMeshActor,center-offset,unreal.Rotator(yaw=yaw))
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(folder))
    actor.set_actor_scale3d(scale)
    component=actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(model)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    if material:
        component.set_material(0,material)
    origin,extent=actor.get_actor_bounds(False)
    assert abs(origin.y)-extent.y>18000 and abs(origin.y)+extent.y<19480,label
    assert (origin.x+extent.x<x0*100+1380 or origin.x-extent.x>x0*100+1820),label
    assert (origin.z-extent.z)/100>=floor-.005,label
    return actor


total=0
for deck,floor,x0 in rooms:
    for side,name in ((-1,'Port'),(1,'Starboard')):
        folder=f'{FOLDER}/Deck {deck}/{name}/Arcade'
        for index,x in enumerate((9.,11.,13.,19.,21.,23.)):
            place('Arcade cabinet',meshes['Arcade_Machine'],x0+x,side*193.75,floor,
                  (.90,.72,1.86),-side*90,material=arcade_variant if index%2 else None)
        for index,x in enumerate((3.25,29.25)):
            place('Pinball',meshes['Pinball_Machine'],x0+x,side*192.67,floor,
                  (1.35,.71,1.80),-side*90,material=pinball_variant if index else None)
        folder=f'{FOLDER}/Deck {deck}/{name}/Pool'
        for x in (5.5,10.75):
            place('Pool table',meshes['Pool_Table'],x0+x,side*183.7,floor,(2.55,1.42,.86))
        place('Pool cue stand',meshes['Pool_Cue_Stand'],x0+1.1,side*183.6,floor,(.36,.31,1.32))
        folder=f'{FOLDER}/Deck {deck}/{name}/Air hockey'
        for x in (21.45,27.):
            top=floor+.88
            place('Air hockey table',meshes['Airhockey_Table'],x0+x,side*183.7,floor,(2.38,1.35,.88))
            for offset in (-.69,.69):
                place('Air hockey paddle',meshes['Airhockey_Paddle'],x0+x+offset,side*183.7,
                      top-.026,(.11,.11,.07),0,False)
            place('Air hockey puck',meshes['Airhockey_Disc'],x0+x+.12,side*183.78,
                  top-.026,(.072,.072,.02),0,False)
        for number,x in enumerate((6.55,26.1),1):
            folder=f'{FOLDER}/Deck {deck}/{name}/Card table {number}'
            cx,cy=x0+x,side*190.1
            top=floor+.79
            table=place('Card table',meshes['Poker_Table'],cx,cy,floor,(1.82,1.82,.79))
            keep=unreal.AttachmentRule.KEEP_WORLD
            # The pack's chair mesh faces +X. Its backrest is on the -X side.
            for index in range(6):
                angle=radians(index*60)
                dx,dy=1.32*cos(angle),1.32*sin(angle)
                yaw=degrees(atan2(-dy,-dx))
                chair=place('Inward-facing card chair',meshes['Chair'],cx+dx,cy+dy,floor,
                            (.55,.56,1.04),yaw)
                direction=chair.get_actor_forward_vector()
                assert direction.x*-dx+direction.y*-dy>1.30
            for idx,(dx,dy) in enumerate(((-.35,-.24),(.17,.41),(.32,-.18),(-.20,.21))):
                stack='Poker_Chip_Stack_01' if idx%2 else 'Poker_Chip_Stack_03'
                chip=place('Poker chip stack',meshes[stack],cx+dx,cy+dy,top+.001,(.075,.075,.052),0,False)
                chip.attach_to_actor(table,'',keep,keep,keep,False)
            for key,dx,dy,yaw in (('CardAce',-.04,-.04,18),('CardQueen',.042,-.015,-12),
                                  ('CardBack',.12,-.21,35),('CardBack',.14,-.25,52)):
                card=place('Playing card',plane,cx+dx,cy+dy,top+.002,(.063,.088,.002),yaw,False,cards[key])
                card.attach_to_actor(table,'',keep,keep,keep,False)
        total+=1

assert total==4
assert levels.save_current_level()
unreal.log('ORION_REC_GAMES_SAVED rooms=4 arcade=24 pinball=8 pool=8 hockey=8 poker=8 chairs=48')
