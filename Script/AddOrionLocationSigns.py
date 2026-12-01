"""Mark the deck and ship location at the main walkable route junctions."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion junction location signs'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level(MAP)

for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) == FOLDER:
        assert actors.destroy_actor(actor)


def sign(deck, location, destination, x,y,floor,yaw):
    for caption, height, size in ((f'DECK {deck}',2.94,37),
                                  (location,2.52,19),
                                  (destination,2.22,15)):
        actor = actors.spawn_actor_from_class(unreal.TextRenderActor,
            unreal.Vector(100*x,100*y,100*(floor+height)),unreal.Rotator(yaw=yaw))
        actor.set_actor_label(f'Deck {deck} / {location} / {caption}')
        actor.set_folder_path(unreal.Name(FOLDER))
        component = actor.get_component_by_class(unreal.TextRenderComponent)
        component.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        component.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
        component.set_text_render_color(unreal.Color(227,237,239,255))
        component.set_text(caption)
        component.set_world_size(size)


for side, name in ((-1,'PORT SIDE'),(1,'STARBOARD SIDE')):
    sign('10',f'{name} · FORWARD','OBSERVATION  /  STAIRS TO DECK 9',
         632.30,side*199.1,1.858252861,0)
    for deck,floor in (('9',18.30),('8',28.25)):
        sign(deck,f'{name} · AFT END OF REC CORRIDOR',
             'STAIR LANDING  /  RECREATION',465.30,side*178.81,floor,-side*90)
        sign(deck,f'{name} · FORWARD END OF REC CORRIDOR',
             'CROSS-CORRIDOR  /  ACCOMMODATIONS',623.79,side*172.,floor,180)
    sign('8',f'{name} · ACCOMMODATIONS','STAIRS UP TO DECK 7',
         635.73,side*58.2,28.25,180)
    sign('7',f'{name} · FORWARD','TRAINING  /  SUPPLY DISTRIBUTION',
         632.53,side*31.,38.,180)

sign('2','CENTRAL · DORSAL CONNECTOR','BRIDGE FORWARD  /  OBSERVATORY AFT',
     -349.,-7.86,165.60,90)
assert levels.save_current_level()
unreal.log('ORION_JUNCTION_SIGNS_SAVED junctions=15')
