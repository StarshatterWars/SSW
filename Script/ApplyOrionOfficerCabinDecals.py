"""Apply the Living Quarters block-line decals to Orion's officer cabin numbers."""
import unreal

MAP = '/Game/ThirdPerson/Maps/OrionCentralCoreReview'
FOLDER = 'Orion officer cabin decals'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assert levels.load_level(MAP)
material = unreal.load_asset('/Game/SciFiOrionMarsLivingQuarters/Materials/MI_Decal_Block_Lines')
assert material
scene=actors.get_all_level_actors()
for actor in scene:
    if str(actor.get_folder_path())==FOLDER:
        assert actors.destroy_actor(actor)

labels=0
headers=[actor for actor in scene if actor.get_actor_label()=='Officer cabin entry header']
for header in headers:
    center,_=header.get_actor_bounds(False)
    deck=min(((10,185.8252861),(11,-234.1747139),(12,-654.1747139)),
             key=lambda item: abs(center.z-287.5-item[1]))[0]
    row=0 if center.y < -2000 else 1
    cell=round((center.x-48700-337.5)/675.)
    caption=f'OFFICER CABIN {deck*100+2*cell+row+1}'
    side=1 if row==0 else -1
    position=unreal.Vector(center.x,center.y+side*10,center.z-4)
    rotation=unreal.Rotator(yaw=-side*90)
    decal=actors.spawn_actor_from_class(unreal.DecalActor,position,rotation)
    decal.set_actor_label('Living Quarters / '+caption)
    decal.set_folder_path(unreal.Name(FOLDER))
    component=decal.get_component_by_class(unreal.DecalComponent)
    component.set_editor_property('decal_size',unreal.Vector(15,104,31))
    component.set_decal_material(material)
    if not any(a.get_actor_label()==caption for a in scene):
        sign=actors.spawn_actor_from_class(unreal.TextRenderActor,
            position+unreal.Vector(0,side*3,0),unreal.Rotator(yaw=side*90))
        sign.set_actor_label(caption)
        sign.set_folder_path(unreal.Name(FOLDER))
        text=sign.get_component_by_class(unreal.TextRenderComponent)
        text.set_text(caption)
        text.set_world_size(19)
        text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        text.set_vertical_alignment(unreal.VerticalTextAligment.EVRTA_TEXT_CENTER)
    labels+=1
assert labels==72,labels
assert levels.save_current_level()
unreal.log(f'ORION_OFFICER_CABIN_DECALS count={labels}')
